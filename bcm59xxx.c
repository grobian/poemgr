/* SPDX-License-Identifier: GPL-2.0-only */

/* BCM59121
 * BCM59111
 * BCM59011
 *
 * This implementation follows the specification at:
 * https://svanheule.net/switches/software/broadcom_poe_control_protocol
 *
 * In short, this is implementing PoE control often found in combination
 * with Realtek devices.  The actual connection to the MCU is via a
 * secondary UART1 and uses a 12-byte protocol.  Numbers transmitted in
 * multi-byte seem to be big-endian.
 */

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <sys/socket.h>

#include "bcm59xxx.h"

#define tracemsg(P, L, V...) \
	do { \
		if (((struct bcm59xxx_priv *)(P))->loglevel >= L) \
			fprintf(L == LOGLEVEL_ERROR ? stderr : stdout, "[poemgr] " V); \
	} while(0)

const char *bcm59xxx_powerlimit_str[] = {
	"22.5W", "26.5W", "31.2W", "37.0W"
};
const char *bcm59xxx_powermode_str[] = {
	"none", "static priority", "dynamic priority", "static", "dynamic"
};
const char *bcm59xxx_portpriority_str[] = {
	"low", "norm", "high", "crit"
};
const char *bcm59xxx_portpwrupmode_str[] = {
	"802.3af", "legacy", "pre-802.3at (pre PoE+)", "802.3at (PoE+)",
	"pre-802.3bt (pre 4PPoE)", "802.3bt (4PPoE)"
};
const char *bcm59xxx_portdetectmode_str[] = {
	"none", "legacy", "802.3af 4-point", "802.3af 4-point + legacy",
	"802.3af 2-point", "802.3af 2-point + legacy"
};
const char *bcm59xxx_portdiscontype_str[] = {
	"none", "AC", "DC" , "DC delay"
};
const char *bcm59xxx_portpwrlimit_str[] = {
	"none", "class", "user"
};
const char *bcm59xxx_portpwrpair_str[] = {
	"pair A (+1,2;-3,6)", "pair B (+3,4;-7,8)"
};
const char *bcm59xxx_portpdtype_str[] = {
	"none", "IEEE", "pre-standard", "ext detection range"
};
const char *bcm59xxx_portfaulttype_str[] = {
	"over-voltage lockout", "MPS absent", "short", "overload",
	"power denied", "thermal shutdown", "startup failure",
	"under-voltage lockout"
};
const char *bcm59xxx_portstate_str[] = {
	"disabled", "searching", "delivering", "test mode",
	"fault", "other fault", "requesting"
};

/**
 * Create connection to MCU.  The BMC59121 protocol makes a serial
 * connection to ttyS1 at 19200 baud.
 */
int bcm59xxx_init
(
	struct poemgr_pse_chip *pse_chip
)
{
	int                   tty;
	struct termios        tio;
	struct bcm59xxx_priv *priv;

	if ((tty = open("/dev/ttyS1", O_RDWR | O_NOCTTY)) < 0)
	{
		fprintf(stderr,
				"[poemgr] failed to open connection to BMC59xxx chip\n");
		return -1;
	}

	if (tcgetattr(tty, &tio) != 0)
	{
		fprintf(stderr,
				"[poemgr] failed to get attributes of BMC59xxx connection\n");
		return -1;
	}

	cfsetospeed(&tio, B19200);
	cfsetispeed(&tio, B19200);
	tio.c_cflag    |= CS8 | CREAD | CLOCAL;
	tio.c_iflag     = 0;
	tio.c_lflag     = 0;
	tio.c_oflag     = 0;
	tio.c_cc[VMIN]  = 12;  /* our protocol demands always 12 bytes */

	if (tcsetattr(tty, TCSANOW, &tio) < 0)
	{
		close(tty);
		return -1;
	}

	memset(pse_chip, 0, sizeof(*pse_chip));

	if ((priv = malloc(sizeof(*priv))) == NULL)
	{
		close(tty);
		return -1;
	}

	memset(priv, 0, sizeof(*priv));

#ifdef ENABLE_DEBUG
	priv->loglevel = LOGLEVEL_DEBUG;
#else
	priv->loglevel = LOGLEVEL_ERROR;
#endif

	priv->tty_fd   = tty;
	pse_chip->priv = priv;

	tracemsg(priv, LOGLEVEL_DEBUG, "exiting bcm59xxx_init\n");

	return 0;
}

/**
 * Close connection to MCU.
 */
int bcm59xxx_end
(
	struct poemgr_pse_chip *pse_chip
)
{
	struct bcm59xxx_priv *priv = pse_chip->priv;

	close(priv->tty_fd);
	free(priv);

	pse_chip->priv = NULL;

	return 0;
}

/**
 * Send command to MCU, and return 12-byte response.  The interpretation
 * of the response is to be done by the caller.  A negative response
 * from this function means the connection to the MCU should be
 * re-established, e.g. after an incomplete response, out of sync
 * message or broken connection.
 * Both request and response should point to 12-byte buffers.
 * The request buffer should have set:
 * - the first byte to the command ID
 * - the third and following bytes the payload, if any
 * - all other bytes set to 0xff
 * The protocol-specific frame ID and checksum are set on the 2nd and
 * final byte respectively.
 */
static int bcm59xxx_sendcmd
(
	struct poemgr_pse_chip *pse_chip,
	ub1                    *request,
	ub1                    *response
)
{
	static unsigned char  frameid = 0;

	struct bcm59xxx_priv *priv    = pse_chip->priv;
	ub1                   sum     = 0;

	/* assign frameid in byte 2 */
	request[0x1] = ++frameid;

	/* compute checksum in final byte */
	sum += request[0x0];
	sum += request[0x1];
	sum += request[0x2];
	sum += request[0x3];
	sum += request[0x4];
	sum += request[0x5];
	sum += request[0x6];
	sum += request[0x7];
	sum += request[0x8];
	sum += request[0x9];
	sum += request[0xa];
	request[0xb] = sum;

	tracemsg(priv, LOGLEVEL_DEBUG,
			 "sendcmd req > "
			 "(%02x) %02x [%02x %02x  "
			 "%02x %02x %02x %02x  "
			 "%02x %02x %02x] = %02x\n",
			 request[0x0], request[0x1], request[0x2], request[0x3],
			 request[0x4], request[0x5], request[0x6], request[0x7],
			 request[0x8], request[0x9], request[0xa], request[0xb]);

	/* TODO: ustream_write/read? to what advantage? */
	if (write(priv->tty_fd, request,  12) != 12)
	{
		tracemsg(priv, LOGLEVEL_ERROR, "sendcmd write() failed for %x! %s\n",
				 request[0x0], strerror(errno));
		return -1;
	}
	if (read(priv->tty_fd, response, 12) != 12)
	{
		tracemsg(priv, LOGLEVEL_ERROR, "sendcmd read() failed for %x! %s\n",
				 request[0x0], strerror(errno));
		return -1;
	}

	tracemsg(priv, LOGLEVEL_DEBUG,
			 "sendcmd rsp < "
			 "(%02x) %02x [%02x %02x  "
			 "%02x %02x %02x %02x  "
			 "%02x %02x %02x] = %02x\n",
			 response[0x0], response[0x1], response[0x2], response[0x3],
			 response[0x4], response[0x5], response[0x6], response[0x7],
			 response[0x8], response[0x9], response[0xa], response[0xb]);

	/* check response checksum */
	sum  = 0;
	sum += response[0x0];
	sum += response[0x1];
	sum += response[0x2];
	sum += response[0x3];
	sum += response[0x4];
	sum += response[0x5];
	sum += response[0x6];
	sum += response[0x7];
	sum += response[0x8];
	sum += response[0x9];
	sum += response[0xa];
	if (sum != response[0xb])
	{
		tracemsg(priv, LOGLEVEL_ERROR,
				 "sendcmd response checksum mismatch %02x != %02x "
				 "for %x command\n",
				 sum, response[0xb], request[0x0]);
		return -1;
	}

	return 0;
}

#define BMC59121_REQ(N,X) \
	ub1 N[12] = { X, 0xff, \
	              0xff, 0xff, 0xff, 0xff, 0xff, \
	              0xff, 0xff, 0xff, 0xff, 0xff }
#define BMC59121_RSP(N) \
	ub1 N[12] = { 0, 0, 0,  0, 0, 0,  0, 0, 0,  0, 0, 0 }

#define LOAD2BE(X)   (((&(X))[0] << 8 | ((&X))[1]) & 0xffff)
#define STOR2BE(X,V) do {(&(X))[0] = ((V) >> 8) & 0xff; \
                         (&(X))[1] =  (V)       & 0xff; } while(0)

/**
 * Enable or disable a port.
 */
int bcm59xxx_set_port_enable
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port,
	ub1                     enable
)
{
	BMC59121_REQ(req, 0x00);
	BMC59121_RSP(rsp);

	req[0x2] = port;
	req[0x3] = enable ? 1 : 0;  /* avoid using 0x02/0x03 forced variants */
	if (bcm59xxx_sendcmd(pse_chip, req, rsp) != 0)
		return -1;

	if (rsp[0x2] != port)
	{
		tracemsg(pse_chip->priv, LOGLEVEL_ERROR,
				 "set_port_enable response port mismatch: %u != %u\n",
				 rsp[0x2], port);
		return -1;
	}
	tracemsg(pse_chip->priv, LOGLEVEL_DEBUG,
			 "set_port_enable: port %u %s -> %u\n",
			 port, enable ? "enable" : "disable", rsp[0x3]);

	return rsp[0x3];
}

/**
 * Enable or disable mapping ports to PSE outputs.
 */
int bcm59xxx_set_global_port_psemapping
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     enable
)
{
	BMC59121_REQ(req, 0x02);
	BMC59121_RSP(rsp);

	req[0x2] = enable;
	if (bcm59xxx_sendcmd(pse_chip, req, rsp) != 0)
		return -1;

	tracemsg(pse_chip->priv, LOGLEVEL_DEBUG,
			 "set_global_port_psemapping: %s -> %u\n",
			 enable ? "enable" : "disable", rsp[0x2]);

	return rsp[0x2];
}

/**
 * Enable or disable PoE on all ports.
 */
int bcm59xxx_set_global_port_enable
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     enable
)
{
	BMC59121_REQ(req, 0x06);
	BMC59121_RSP(rsp);

	req[0x2] = enable;
	if (bcm59xxx_sendcmd(pse_chip, req, rsp) != 0)
		return -1;

	tracemsg(pse_chip->priv, LOGLEVEL_DEBUG,
			 "set_global_port_enable: %s -> %u\n",
			 enable ? "enable" : "disable", rsp[0x2]);

	return rsp[0x2];
}

/**
 * Set port power limit for all ports.
 * @limit  power limit
 */
int bcm59xxx_set_global_port_powerlimit
(
	struct poemgr_pse_chip *pse_chip,
	bcm59xxx_powerlimit     limit
)
{
	BMC59121_REQ(req, 0x07);
	BMC59121_RSP(rsp);

	req[0x2] = (ub1)limit;
	if (bcm59xxx_sendcmd(pse_chip, req, rsp) != 0)
		return -1;

	tracemsg(pse_chip->priv, LOGLEVEL_DEBUG,
			 "set_global_port_powerlimit: %s -> %u\n",
			 bcm59xxx_powerlimit_str[limit], rsp[0x2]);

	return rsp[0x2];
}

/**
 * Set port power limit type.
 * @port   port to apply limit to
 * @limit  none, class or user
 */
int bcm59xxx_set_port_pwrlimittype
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port,
	bcm59xxx_portpwrlimit   limit
)
{
	BMC59121_REQ(req, 0x15);
	BMC59121_RSP(rsp);

	req[0x2] = port;
	req[0x3] = (ub1)limit;

	if (bcm59xxx_sendcmd(pse_chip, req, rsp) != 0)
		return -1;

	if (rsp[0x2] != port)
	{
		tracemsg(pse_chip->priv, LOGLEVEL_ERROR,
				 "set_port_pwrlimittype response port mismatch: %u != %u\n",
				 rsp[0x2], port);
		return -1;
	}
	tracemsg(pse_chip->priv, LOGLEVEL_DEBUG,
			 "set_port_pwrlimittype: port %u %s -> %u\n",
			 port, bcm59xxx_portpwrlimit_str[limit], rsp[0x3]);

	return rsp[0x3];
}

/**
 * Set port power budget.
 * @port   port to apply budget to
 * @power  value in Watts of maximum power to deliver
 */
int bcm59xxx_set_port_powerlimit
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port,
	ub1                     power
)
{
	BMC59121_REQ(req, 0x16);
	BMC59121_RSP(rsp);

	req[0x2] = port;
	req[0x3] = (ub1)(power * 10 / 2);  /* units of 0.2W */

	if (bcm59xxx_sendcmd(pse_chip, req, rsp) != 0)
		return -1;

	if (rsp[0x2] != port)
	{
		tracemsg(pse_chip->priv, LOGLEVEL_ERROR,
				 "set_port_powerlimit response port mismatch: %u != %u\n",
				 rsp[0x2], port);
		return -1;
	}
	tracemsg(pse_chip->priv, LOGLEVEL_DEBUG,
			 "set_port_powerlimit: port %u %uW -> %u\n",
			 port, power, rsp[0x3]);

	return rsp[0x3];
}

/**
 * Set power management mode.  Unclear what this does precisely, but at
 * least we can enable port priority feature this way.
 * @mode  power mode
 */
int bcm59xxx_set_global_power_mode
(
	struct poemgr_pse_chip *pse_chip,
	bcm59xxx_powermode      mode
)
{
	BMC59121_REQ(req, 0x17);
	BMC59121_RSP(rsp);

	req[0x2] = (ub1)mode;

	if (bcm59xxx_sendcmd(pse_chip, req, rsp) != 0)
		return -1;

	tracemsg(pse_chip->priv, LOGLEVEL_DEBUG,
			 "set_global_power_mode: %s -> %u\n",
			 bcm59xxx_powermode_str[mode], rsp[0x2]);

	return rsp[0x2];
}

/**
 * Set global power budget.
 * @pse    PSE controller index number
 * @power  total power the PoE switch can deliver in Watt
 * @guard  power to keep reserved in case of overload in Watt
 */
int bcm59xxx_set_global_powerbudget
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     pse,
	ub2                     power,
	ub2                     guard
)
{
	BMC59121_REQ(req, 0x18);
	BMC59121_RSP(rsp);

	/* command expects arguments to be in units of 0.1W */
	power *= 10;
	guard *= 10;

	req[0x2] = pse;
	STOR2BE(req[0x3], power);
	STOR2BE(req[0x5], guard);

	if (bcm59xxx_sendcmd(pse_chip, req, rsp) != 0)
		return -1;

	if (rsp[0x2] != pse)
	{
		tracemsg(pse_chip->priv, LOGLEVEL_ERROR,
				 "bcm59xxx_set_global_powerbudget response "
				 "pse mismatch: %u != %u\n",
				 rsp[0x2], pse);
		return -1;
	}
	tracemsg(pse_chip->priv, LOGLEVEL_DEBUG,
			 "bcm59xxx_set_global_powerbudget: pse %u %uW, %uW guard -> %u\n",
			 pse, power / 10, guard / 10, rsp[0x3]);

	return rsp[0x3];
}

/**
 * Set port priority in power budget shortage.  Ports with lower
 * priority will be switched off first.
 * @port      port index
 * @priority  port priority
 */
int bcm59xxx_set_port_priority
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port,
	bcm59xxx_portpriority   priority
)
{
	BMC59121_REQ(req, 0x1a);
	BMC59121_RSP(rsp);

	req[0x2] = port;
	req[0x3] = (ub1)priority;

	if (bcm59xxx_sendcmd(pse_chip, req, rsp) != 0)
		return -1;

	if (rsp[0x2] != port)
	{
		tracemsg(pse_chip->priv, LOGLEVEL_ERROR,
				 "set_port_priority response port mismatch: %u != %u\n",
				 rsp[0x2], port);
		return -1;
	}
	tracemsg(pse_chip->priv, LOGLEVEL_DEBUG,
			 "set_port_priority: port %u %s -> %u\n",
			 port, bcm59xxx_portpriority_str[priority], rsp[0x3]);

	return rsp[0x3];
}

/**
 * Set port power-up mode.
 * @port  port index
 * @mode  port power-up mode
 */
int bcm59xxx_set_port_powerupmode
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port,
	bcm59xxx_portpwrupmode  mode
)
{
	BMC59121_REQ(req, 0x1c);
	BMC59121_RSP(rsp);

	req[0x2] = port;
	req[0x3] = (ub1)mode;

	if (bcm59xxx_sendcmd(pse_chip, req, rsp) != 0)
		return -1;

	if (rsp[0x2] != port)
	{
		tracemsg(pse_chip->priv, LOGLEVEL_ERROR,
				 "set_port_powerupmode response port mismatch: %u != %u\n",
				 rsp[0x2], port);
		return -1;
	}
	tracemsg(pse_chip->priv, LOGLEVEL_DEBUG,
			 "set_port_powerupmode: port %u %s -> %u\n",
			 port, bcm59xxx_portpwrupmode_str[mode], rsp[0x3]);

	return rsp[0x3];
}

/**
 * Get system info.  This mostly identifies the device, doesn't reveal
 * any configuration.
 */
int bcm59xxx_get_system_info
(
	struct poemgr_pse_chip *pse_chip
)
{
	struct bcm59xxx_priv *priv    = pse_chip->priv;
	char                 *p;
	size_t                len;
	size_t                siz;
	BMC59121_REQ(req, 0x20);
	BMC59121_RSP(rsp);

	if (bcm59xxx_sendcmd(pse_chip, req, rsp) != 0)
		return -1;

	priv->system_info.max_ports    = rsp[0x3];
	priv->system_info.port_map_set = rsp[0x4];

	switch (LOAD2BE(rsp[0x5]))
	{
		case 0xe011:
			snprintf(priv->system_info.device_id_str,
					 sizeof(priv->system_info.device_id_str),
					 "BCM59011");
			break;
		case 0xe111:
			snprintf(priv->system_info.device_id_str,
					 sizeof(priv->system_info.device_id_str),
					 "BCM59111");
			break;
		case 0xe121:
			snprintf(priv->system_info.device_id_str,
					 sizeof(priv->system_info.device_id_str),
					 "BCM59121");
			break;
		default:
			snprintf(priv->system_info.device_id_str,
					 sizeof(priv->system_info.device_id_str),
					 "?? %X%X", rsp[0x5], rsp[0x6]);
			break;
	}

	snprintf(priv->system_info.version_str,
			 sizeof(priv->system_info.version_str),
			 "%u.%u", rsp[0x7], rsp[0xa]);

	switch (rsp[0x8])
	{
		case 0x00:
			snprintf(priv->system_info.mcu_type_str,
					 sizeof(priv->system_info.mcu_type_str),
					 "ST Micro ST32F100");
			break;
		case 0x01:
			snprintf(priv->system_info.mcu_type_str,
					 sizeof(priv->system_info.mcu_type_str),
					 "Nuvoton M05xx LAN");
			break;
		case 0x02:
			snprintf(priv->system_info.mcu_type_str,
					 sizeof(priv->system_info.mcu_type_str),
					 "ST Micro STF030C8");
			break;
		case 0x03:
			snprintf(priv->system_info.mcu_type_str,
					 sizeof(priv->system_info.mcu_type_str),
					 "Nuvoton M058SAN");
			break;
		case 0x04:
			snprintf(priv->system_info.mcu_type_str,
					 sizeof(priv->system_info.mcu_type_str),
					 "Nuvoton NUC122");
			break;
		default:
			snprintf(priv->system_info.mcu_type_str,
					 sizeof(priv->system_info.mcu_type_str),
					 "?? %x", rsp[0x8]);
			break;
	}

	p   = priv->system_info.system_status_str;
	siz = sizeof(priv->system_info.system_status_str);
	len = 0;
	if (rsp[0x9] & (1 << 0))
	{
		len = snprintf(p, siz, "unsaved configuration changes");
		if (len < siz)
		{
			siz -= len;
			p   += len;
		}
	}
	if (rsp[0x9] & (1 << 2))
	{
		len = snprintf(p, siz, "%s\"remote enable\" signal is active",
					   len > 0 ? ", " : "");
		if (len < siz)
		{
			siz -= len;
			p   += len;
		}
	}
	if (rsp[0x9] & (1 << 3))
	{
		len = snprintf(p, siz, "%soutput pairing enabled",
					   len > 0 ? ", " : "");
		if (len < siz)
		{
			siz -= len;
			p   += len;
		}
	}

	tracemsg(priv, LOGLEVEL_DEBUG, "get_system_info: "
			 "max_ports=%u, port_map_set=%u, device_id=%s, "
			 "version=%s, mcu_type=%s, status=%s\n",
			 priv->system_info.max_ports,
			 priv->system_info.port_map_set,
			 priv->system_info.device_id_str,
			 priv->system_info.version_str,
			 priv->system_info.mcu_type_str,
			 priv->system_info.system_status_str);

	return 0;
}

/**
 * Get power statics for the entire switch.
 */
int bcm59xxx_get_global_powerstats
(
	struct poemgr_pse_chip *pse_chip
)
{
	struct bcm59xxx_priv *priv    = pse_chip->priv;
	BMC59121_REQ(req, 0x23);
	BMC59121_RSP(rsp);

	if (bcm59xxx_sendcmd(pse_chip, req, rsp) != 0)
		return -1;

	priv->power.consumed      = (float)(LOAD2BE(rsp[0x2])) * 0.1;
	priv->power.budget        = (float)(LOAD2BE(rsp[0x4])) * 0.1;
	priv->power.b3            = rsp[0x6];
	priv->power.high_power    = rsp[0x7];
	priv->power.gb_hysteresis = (float)(rsp[0x8]) * 0.1;

	priv->power.last_update_power = time(NULL);

	tracemsg(priv, LOGLEVEL_DEBUG, "get_global_powerstats: "
			 "consumed=%f, budget=%f, b3=%u, "
			 "high_power=%u, gb_hysteresis=%f\n",
			 priv->power.consumed,
			 priv->power.budget,
			 priv->power.b3,
			 priv->power.high_power,
			 priv->power.gb_hysteresis);

	return 0;
}

/**
 * Get port configuration.
 * @port  port index
 */
int bcm59xxx_get_port_config
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port
)
{
	struct bcm59xxx_priv *priv    = pse_chip->priv;
	BMC59121_REQ(req, 0x25);
	BMC59121_RSP(rsp);

	req[0x2] = port;

	if (bcm59xxx_sendcmd(pse_chip, req, rsp) != 0)
		return -1;

	if (rsp[0x2] != port)
		return -1;

	priv->ports[port].enable                = rsp[0x3] ? 1 : 0;
	priv->ports[port].auto_powerup          = rsp[0x4] ? 1 : 0;
	priv->ports[port].detection_type        = rsp[0x5];
	priv->ports[port].classification_enable = rsp[0x6] ? 1 : 0;
	priv->ports[port].disconnect            = rsp[0x7];
	priv->ports[port].power_pair            = rsp[0x8] ? 1 : 0;

	priv->ports[port].last_update_conf      = time(NULL);

	tracemsg(priv, LOGLEVEL_DEBUG, "get_port_config: "
			 "enable=%u, auto_powerup=%u, detection_type=%s, "
			 "classification_enable=%s, disconnect=%s, power_pair=%s\n",
			 priv->ports[port].enable,
			 priv->ports[port].auto_powerup,
			 bcm59xxx_portdetectmode_str[priv->ports[port].detection_type],
			 priv->ports[port].classification_enable ? "enabled" : "disabled",
			 bcm59xxx_portdiscontype_str[priv->ports[port].disconnect],
			 bcm59xxx_portpwrpair_str[priv->ports[port].power_pair]);

	return 0;
}

/**
 * Get extended port configuration.
 * @port  port index
 */
int bcm59xxx_get_port_extconfig
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port
)
{
	struct bcm59xxx_priv *priv    = pse_chip->priv;
	BMC59121_REQ(req, 0x26);
	BMC59121_RSP(rsp);

	req[0x2] = port;

	if (bcm59xxx_sendcmd(pse_chip, req, rsp) != 0)
		return -1;

	if (rsp[0x2] != port)
		return -1;

	priv->ports[port].powerup_mode          = rsp[0x3];
	priv->ports[port].power_limit_type      = rsp[0x4];
	priv->ports[port].power_budget          = (float)(rsp[0x5]) * 0.2;
	priv->ports[port].priority              = rsp[0x6];
	priv->ports[port].primary_pse_output    = rsp[0x7];
	priv->ports[port].secondary_pse_output  = rsp[0x8];
	priv->ports[port].primary_power_limit   = rsp[0x9];

	priv->ports[port].last_update_extconf   = time(NULL);

	tracemsg(priv, LOGLEVEL_DEBUG, "get_port_extconfig: "
			 "powerup_mode=%s, power_limit_type=%s, power_budget=%f, "
			 "priority=%s, primary_pse_output=%u, secondary_pse_output=%u, "
			 "primary_power_limit=%u\n",
			 bcm59xxx_portpwrupmode_str[priv->ports[port].powerup_mode],
			 bcm59xxx_portpwrlimit_str[priv->ports[port].power_limit_type],
			 priv->ports[port].power_budget,
			 bcm59xxx_portpriority_str[priv->ports[port].priority],
			 priv->ports[port].primary_pse_output,
			 priv->ports[port].secondary_pse_output,
			 priv->ports[port].primary_power_limit);

	return 0;
}

/**
 * Get all port configuration.  This is a multi-call, where 4 ports in
 * one call can be queried.  If a port is unnecessary, repeat the index
 * for the previous port to stop processing this and any further ports.
 * @port1  port index
 * @port2  port index
 * @port3  port index
 * @port4  port index
 */
int bcm59xxx_get_port_allconfig
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port1,
	ub1                     port2,
	ub1                     port3,
	ub1                     port4
)
{
	struct bcm59xxx_priv *priv    = pse_chip->priv;
	ub1                   ports[] = { port1, port2, port3, port4, port4 };
	ub1                   i;
	ub1                   payload;
	BMC59121_REQ(req, 0x28);
	BMC59121_RSP(rsp);

	for (i = 0; i == 0 || ports[i - 1] != ports[i]; i++)
	{
		req[0x2 + (i * 2)] = ports[i];
		req[0x3 + (i * 2)] = 0x01;
	}

	if (bcm59xxx_sendcmd(pse_chip, req, rsp) != 0)
		return -1;

	for (i = 0; i == 0 || ports[i - 1] != ports[i]; i++)
	{
		if (rsp[0x2 + (i * 2)] != ports[i])
			return -1;

		payload = rsp[0x3 + (i * 2)];
		priv->ports[ports[i]].state              = payload & 0xf;
		payload >>= 4;
		switch (priv->ports[ports[i]].state)
		{
			case PORTSTATE_DELIVERING:
			case PORTSTATE_REQUESTING:
				priv->ports[ports[i]].class_info = payload & 0x7;
				break;
			default:
				priv->ports[ports[i]].fault_type = payload & 0x7;
				break;
		}
		payload >>= 3;
		priv->ports[ports[i]].pd_type            = payload;  /* IEEE */

		priv->ports[ports[i]].last_update_conf   = time(NULL);
	}

	return 0;
}

/**
 * Get extended device config.
 */
int bcm59xxx_get_global_devconfig
(
	struct poemgr_pse_chip *pse_chip
)
{
	struct bcm59xxx_priv *priv    = pse_chip->priv;
	BMC59121_REQ(req, 0x2b);
	BMC59121_RSP(rsp);

	if (bcm59xxx_sendcmd(pse_chip, req, rsp) != 0)
		return -1;

	/* the other bytes are unknown what they are, so we ignore them */
	priv->system_info.uvlo_threshold = rsp[0x2];
	priv->system_info.ovlo_threshold = rsp[0x7];
	priv->system_info.num_pse        = rsp[0x8];

	if (priv->system_info.num_pse == 0xff ||
		priv->system_info.num_pse == 0x00)
	{
		/* when unset (0xff) or clearly not possible (0x00), default to
		 * a single PSE */
		priv->system_info.num_pse = 1;
	}

	tracemsg(priv, LOGLEVEL_DEBUG, "get_global_devconfig: "
			 "uvlo_threshold=%u, ovlo_threshold=%u, num_pse=%u\n",
			 priv->system_info.uvlo_threshold,
			 priv->system_info.ovlo_threshold,
			 priv->system_info.num_pse);

	return 0;
}

/**
 * Get port measurements.
 * @port  port index
 */
int bcm59xxx_get_port_measurements
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port
)
{
	struct bcm59xxx_priv *priv    = pse_chip->priv;
	BMC59121_REQ(req, 0x30);
	BMC59121_RSP(rsp);

	req[0x2] = port;

	if (bcm59xxx_sendcmd(pse_chip, req, rsp) != 0)
		return -1;

	if (rsp[0x2] != port)
		return -1;

	priv->ports[port].voltage_mv    = (float)(LOAD2BE(rsp[0x3])) * 64.45;
	priv->ports[port].current_ma    = LOAD2BE(rsp[0x5]);
	priv->ports[port].temperature_c = (float)(220 - LOAD2BE(rsp[0x7])) * 1.25;
	priv->ports[port].power_w       = (float)(LOAD2BE(rsp[0x9])) * 0.1;

	priv->ports[port].last_update_measure = time(NULL);

	tracemsg(priv, LOGLEVEL_DEBUG, "get_port_measurements: "
			 "voltage_mv=%f, current_ma=%u, temperature_c=%f, "
			 "power_w=%f\n",
			 priv->ports[port].voltage_mv,
			 priv->ports[port].current_ma,
			 priv->ports[port].temperature_c,
			 priv->ports[port].power_w);

	return 0;
}
