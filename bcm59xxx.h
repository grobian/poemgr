/* SPDX-License-Identifier: GPL-2.0-only */

#ifndef BCM59121_H
#define BCM59121_H 1

#include <termios.h>

#include "poemgr.h"

typedef unsigned char  ub1;
typedef unsigned short ub2;
typedef unsigned int   ub4;

enum bcm59xxx_powerlimit {
	POWERLIMIT_22_5W                  = 0x00,
	POWERLIMIT_26_5W                  = 0x01,
	POWERLIMIT_31_2W                  = 0x02,
	POWERLIMIT_37_0W                  = 0x03
};
typedef enum bcm59xxx_powerlimit bcm59xxx_powerlimit;
extern const char *bcm59xxx_powerlimit_str[];

enum bcm59xxx_powermode {
	POWERMODE_NONE                    = 0x00,
	POWERMODE_STATIC_PRIORITY         = 0x01,
	POWERMODE_DYNAMIC_PRIORITY        = 0x02,
	POWERMODE_STATIC                  = 0x03,
	POWERMODE_DYNAMIC                 = 0x04
};
typedef enum bcm59xxx_powermode bcm59xxx_powermode;
extern const char *bcm59xxx_powermode_str[];

enum bcm59xxx_portpriority {
	PORTPRIORITY_LOW                  = 0x00,
	PORTPRIORITY_NORM                 = 0x01,
	PORTPRIORITY_HIGH                 = 0x02,
	PORTPRIORITY_CRIT                 = 0x03
};
typedef enum bcm59xxx_portpriority bcm59xxx_portpriority;
extern const char *bcm59xxx_portpriority_str[];

enum bcm59xxx_portpwrupmode {
	PORTPWRUPMODE_802_3AF             = 0x00,
#define PORTPWRUPMODE_POE               PORTPWRUPMODE_802_3AF
	PORTPWRUPMODE_LEGACY              = 0x01,
	PORTPWRUPMODE_PRE_802_3AT         = 0x02,
#define PORTPWRUPMODE_PRE_POEPLUS       PORTPWRUPMODE_PRE_802_3AT
	PORTPWRUPMODE_802_3AT             = 0x03,
#define PORTPWRUPMODE_POEPLUS           PORTPWRUPMODE_802_3AT
	PORTPWRUPMODE_PRE_802_3BT         = 0x04,
#define PORTPWRUPMODE_PRE_4PPOE         PORTPWRUPMODE_PRE_802_3BT
	PORTPWRUPMODE_802_3BT             = 0x05
#define PORTPWRUPMODE_4PPOE             PORTPWRUPMODE_802_3BT
};
typedef enum bcm59xxx_portpwrupmode bcm59xxx_portpwrupmode;
extern const char *bcm59xxx_portpwrupmode_str[];

enum bcm59xxx_portdetectmode {
	PORTDETECTMODE_NONE               = 0x00,
	PORTDETECTMODE_LEGACY             = 0x01,
	PORTDETECTMODE_802_3AF_4P         = 0x02,
	PORTDETECTMODE_802_3AF_4P_LEGACY  = 0x03,
	PORTDETECTMODE_802_3AF_2P         = 0x04,
	PORTDETECTMODE_802_3AF_2P_LEGACY  = 0x05
};
typedef enum bcm59xxx_portdetectmode bcm59xxx_portdetectmode;
extern const char *bcm59xxx_portdetectmode_str[];

enum bcm59xxx_portdiscontype {
	PORTDISCONTYPE_NONE               = 0x00,
	PORTDISCONTYPE_AC                 = 0x01,
	PORTDISCONTYPE_DC                 = 0x02,
	PORTDISCONTYPE_DC_DELAY           = 0x03
};
typedef enum bcm59xxx_portdiscontype bcm59xxx_portdiscontype;
extern const char *bcm59xxx_portdiscontype_str[];

enum bcm59xxx_portpwrlimit {
	PORTPWRLIMIT_NONE                 = 0x00,
	PORTPWRLIMIT_CLASS                = 0x01,
	PORTPWRLIMIT_USER                 = 0x02
};
typedef enum bcm59xxx_portpwrlimit bcm59xxx_portpwrlimit;
extern const char *bcm59xxx_portpwrlimit_str[];

enum bcm59xxx_portpdtype {
	PORTPDTYPE_NONE                   = 0x00,
	PORTPDTYPE_IEEE                   = 0x01,
	PORTPDTYPE_PRESTANDARD            = 0x02,
	PORTPDTYPE_EXTDETECTRANGE         = 0x03
};
typedef enum bcm59xxx_portpdtype bcm59xxx_portpdtype;
extern const char *bcm59xxx_portpdtype_str[];

enum bcm59xxx_portfaulttype {
	PORTFAULTTYPE_OVLO                = 0x00,
	PORTFAULTTYPE_MPSABSENT           = 0x01,
	PORTFAULTTYPE_SHORT               = 0x02,
	PORTFAULTTYPE_OVERLOAD            = 0x03,
	PORTFAULTTYPE_POWERDENIED         = 0x04,
	PORTFAULTTYPE_THERMALSHUTDOWN     = 0x05,
	PORTFAULTTYPE_STARTUPFAIL         = 0x06,
	PORTFAULTTYPE_UVLO                = 0x07
};
typedef enum bcm59xxx_portfaulttype bcm59xxx_portfaulttype;
extern const char *bcm59xxx_portfaulttype_str[];

enum bcm59xxx_portstate {
	PORTSTATE_DISABLED                = 0x00,
	PORTSTATE_SEARCHING               = 0x01,
	PORTSTATE_DELIVERING              = 0x02,
	PORTSTATE_TESTMODE                = 0x03,
	PORTSTATE_FAULT                   = 0x04,
	PORTSTATE_OTHERFAULT              = 0x05,
	PORTSTATE_REQUESTING              = 0x06
};
typedef enum bcm59xxx_portstate bcm59xxx_portstate;
extern const char *bcm59xxx_portstate_str[];

enum bcm59xxx_portpwrpair {
	PORTPWRPAIR_A                     = 0x00,
	PORTPWRPAIR_B                     = 0x01
};
typedef enum bcm59xxx_portpwrpair bcm59xxx_portpwrpair;
extern const char *bcm59xxx_portpwrpair_str[];

enum bcm59xxx_loglevel {
	LOGLEVEL_ERROR = 1,
	LOGLEVEL_WARN,
	LOGLEVEL_INFO,
	LOGLEVEL_DEBUG
};
typedef enum bcm59xxx_loglevel bcm59xxx_loglevel;

/* this structure stores all output from various get_* commands as they
 * are often to be cached anyway */
struct bcm59xxx_priv {
	int                          tty_fd;
	bcm59xxx_loglevel            loglevel;
	struct {
		/* 0x20 */
		ub1                      max_ports;
		ub1                      port_map_set;
		char                     device_id_str[12];
		char                     version_str[8];  /* xxx.yyy\0 */
		char                     mcu_type_str[24];
		char                     system_status_str[72];

		/* 0x2b */
		ub1                      uvlo_threshold;
		ub1                      ovlo_threshold;
		ub1                      num_pse;
	}   system_info;
	struct {
		/* 0x21 or 0x28 */
		bcm59xxx_portstate       state;
		bcm59xxx_portfaulttype   fault_type;
		ub1                      class_info;  /* 0-8 PD device class */
		bcm59xxx_portpdtype      pd_type;
#if TODO
		/* 0x21 */
		ub1                      mpss_mask;
		ub1                      power_mode;
		ub1                      chan_pwr;
		ub1                      pd_alt;
#endif

#if TODO
		/* 0x22 */
		ub1                      overload_cnt;
		ub1                      short_cnt;
		ub1                      denied_cnt;
		ub1                      mps_absent_cnt;
		ub1                      invalid_signature_cnt;
#endif

		/* 0x25 */
		ub1                      enable:1;
		ub1                      auto_powerup:1;
		ub1                      classification_enable:1;
		bcm59xxx_portpwrpair     power_pair;
		bcm59xxx_portdetectmode  detection_type;
		bcm59xxx_portdiscontype  disconnect;

		/* 0x26 */
		bcm59xxx_portpwrupmode   powerup_mode;
		bcm59xxx_portpwrlimit    power_limit_type;
		float                    power_budget;
		bcm59xxx_portpriority    priority;
		ub1                      primary_pse_output;
		ub1                      secondary_pse_output;
		ub1                      primary_power_limit;

		/* 0x30 */
		float                    voltage_mv;
		ub2                      current_ma;
		float                    temperature_c;
		float                    power_w;

		time_t                   last_update_status;   /* 0x21 or 0x28 */
		time_t                   last_update_conf;     /* 0x25 */
		time_t                   last_update_extconf;  /* 0x26 */
		time_t                   last_update_measure;  /* 0x30 */
	}  *ports;
	struct {
		/* 0x23 */
		float                    consumed;
		float                    budget;
		ub1                      b3;
		ub1                      high_power;
		float                    gb_hysteresis;

		time_t                   last_update_power;
	}   power;
};

int bcm59xxx_init
(
	struct poemgr_pse_chip *pse_chip
);

int bcm59xxx_end
(
	struct poemgr_pse_chip *pse_chip
);

int bcm59xxx_set_port_enable
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port,
	ub1                     enable
);

int bcm59xxx_set_global_port_psemapping
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     enable
);

int bcm59xxx_set_global_port_enable
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     enable
);

int bcm59xxx_set_global_port_powerlimit
(
	struct poemgr_pse_chip *pse_chip,
	bcm59xxx_powerlimit     limit
);

int bcm59xxx_set_port_pwrlimittype
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port,
	bcm59xxx_portpwrlimit   limit
);

int bcm59xxx_set_port_powerlimit
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port,
	ub1                     power
);

int bcm59xxx_set_global_power_mode
(
	struct poemgr_pse_chip *pse_chip,
	bcm59xxx_powermode      mode
);

int bcm59xxx_set_global_powerbudget
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     pse,
	ub2                     power,
	ub2                     guard
);

int bcm59xxx_set_port_priority
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port,
	bcm59xxx_portpriority   priority
);

int bcm59xxx_set_port_powerupmode
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port,
	bcm59xxx_portpwrupmode  mode
);

int bcm59xxx_get_system_info
(
	struct poemgr_pse_chip *pse_chip
);

int bcm59xxx_get_global_powerstats
(
	struct poemgr_pse_chip *pse_chip
);

int bcm59xxx_get_port_config
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port
);

int bcm59xxx_get_port_extconfig
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port
);

int bcm59xxx_get_port_allconfig
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port1,
	ub1                     port2,
	ub1                     port3,
	ub1                     port4
);

int bcm59xxx_get_global_devconfig
(
	struct poemgr_pse_chip *pse_chip
);

int bcm59xxx_get_port_measurements
(
	struct poemgr_pse_chip *pse_chip,
	ub1                     port
);

#endif
