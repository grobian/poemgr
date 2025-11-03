/* SPDX-License-Identifier: GPL-2.0-only */

#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <string.h>

#include "poemgr.h"
#include "bcm59xxx.h"

/* we can have multiple (see priv->system.num_psu) but the code make
 * assumptions of PSE being a parent to ports, while they can have
 * arbitrary relationships */
#define BCMPOE_PSE_NUM_CHIPS 1
#define BCMPOE_PSE_CHIP_IDX  0

/* forward decl for registration in pse struct */
static int bcm59xxx_export_metric
(
	struct poemgr_pse_chip *pse_chip,
	struct poemgr_metric   *output,
	int                     metric
);


/**
 * Connect to MCU, retrieve system info to identify its capabilities.
 */
static int poemgr_bcmpoe_init_chip
(
	struct poemgr_ctx *ctx
)
{
	struct poemgr_pse_chip *psechip =
		poemgr_profile_pse_chip_get(ctx->profile, BCMPOE_PSE_CHIP_IDX);
	struct bcm59xxx_priv   *priv;

	if (bcm59xxx_init(psechip) != 0 ||
		bcm59xxx_get_system_info(psechip) != 0 ||
		bcm59xxx_get_global_devconfig(psechip) != 0)
	{
		if (psechip->priv != NULL)
			bcm59xxx_end(psechip);
		return 1;
	}

	priv                    = psechip->priv;
	ctx->profile->num_ports = priv->system_info.max_ports;
	psechip->model          = priv->system_info.device_id_str;
	psechip->num_metrics    = 0;
	psechip->export_metric  = &bcm59xxx_export_metric;

	priv->ports             = malloc(sizeof(*priv->ports) *
									 priv->system_info.max_ports);
	memset(priv->ports, 0, sizeof(*priv->ports) * priv->system_info.max_ports);

	return 0;
}

/**
 * Close connection to MCU.
 */
static int poemgr_bcmpoe_deinit_chip
(
	struct poemgr_ctx *ctx
)
{
	struct poemgr_pse_chip *psechip =
		poemgr_profile_pse_chip_get(ctx->profile, BCMPOE_PSE_CHIP_IDX);
	struct bcm59xxx_priv   *priv    = psechip->priv;

	if (priv->ports != NULL)
		free(priv->ports);

	if (bcm59xxx_end(psechip))
		return 1;

	return 0;
}

/**
 * Returns whether connection to MCU is present.
 */
static int poemgr_bcmpoe_ready
(
	struct poemgr_ctx *ctx
)
{
	struct poemgr_pse_chip *psechip =
		poemgr_profile_pse_chip_get(ctx->profile, BCMPOE_PSE_CHIP_IDX);

	return psechip->priv != NULL;
}

/**
 * Perform some one-time setup necessary for further configuration.
 */
static int poemgr_bcmpoe_enable_chip
(
	struct poemgr_ctx *ctx
)
{
	struct poemgr_pse_chip *psechip =
		poemgr_profile_pse_chip_get(ctx->profile, BCMPOE_PSE_CHIP_IDX);

	/* allow ports to be given priorities */
	if (bcm59xxx_set_global_power_mode(psechip,
									   POWERMODE_DYNAMIC_PRIORITY) != 0)
		return -1;

	/* disable mapping ports to PSEs, we don't support that yet */
	if (bcm59xxx_set_global_port_psemapping(psechip, 0) != 0)
		return -1;

	return 0;
}

/**
 * Disable.  No-op.
 * There's nothing to disable here.
 */
static int poemgr_bcmpoe_disable_chip
(
	struct poemgr_ctx *ctx
)
{
	(void)ctx;

	return 0;
}

static int poemgr_bcmpoe_update_port_status
(
	struct poemgr_ctx *ctx,
	int                port
)
{
	struct poemgr_pse_chip      *psechip       =
		poemgr_profile_pse_chip_get(ctx->profile, BCMPOE_PSE_CHIP_IDX);
	struct poemgr_port_status   *port_status   = &ctx->ports[port].status;
	struct bcm59xxx_priv        *priv          = psechip->priv;

	if (bcm59xxx_get_port_config(psechip, port) != 0 ||
		bcm59xxx_get_port_extconfig(psechip, port) != 0 ||
		bcm59xxx_get_port_measurements(psechip, port) != 0)
	{
		return -1;
	}

	port_status->power = (int)priv->ports[port].power_w;
	port_status->active = priv->ports[port].state == PORTSTATE_DELIVERING;
	port_status->power_limit = (int)priv->ports[port].power_budget;
	port_status->enabled = priv->ports[port].enable;
	port_status->faults = priv->ports[port].state == PORTSTATE_FAULT;
	port_status->poe_class = 0; /* FIXME, this is a meaningless number */

	return 0;
}

static int poemgr_bcmpoe_update_output_status
(
	struct poemgr_ctx *ctx
)
{
	struct poemgr_pse_chip      *psechip       =
		poemgr_profile_pse_chip_get(ctx->profile, BCMPOE_PSE_CHIP_IDX);
	struct bcm59xxx_priv        *priv          = psechip->priv;

	if (bcm59xxx_get_global_powerstats(psechip) != 0)
		return -1;

	ctx->output_status.power_budget = (int)priv->power.budget;

	return 0;
}

static int poemgr_bcmpoe_update_input_status
(
	struct poemgr_ctx *ctx
)
{
	/* FIXME, this is a per-port setting, applied to the whole device */
	ctx->input_status.type = POEMGR_POE_TYPE_AF;

	return 0;
}

/**
 * Helper function to convert class name into power mode constant.
 */
static bcm59xxx_portpwrupmode poemgr_bcmpoe_pwrmode_from_str
(
	const char *pwrtpe
)
{
	bcm59xxx_portpwrupmode pwrmode;

	if (pwrtpe == NULL)
		return PORTPWRUPMODE_POE; /* cannot be less than this */

	if (strcasecmp(pwrtpe, "802.3bt") == 0 ||
		strcasecmp(pwrtpe, "PoE++") == 0 ||
		strcasecmp(pwrtpe, "4PPoE") == 0)
	{
		/* these switches don't support PoE++/802.3bt AFAICT,
		 * downgrade to PoE+/802.3at */
		pwrmode = PORTPWRUPMODE_POEPLUS;
	}
	else if (strcasecmp(pwrtpe, "802.3at") == 0 ||
			 strcasecmp(pwrtpe, "PoE+") == 0)
	{
		pwrmode = PORTPWRUPMODE_POEPLUS;
	}
	else
	{
		/* we don't support pre- modes, or "legacy", should we? */
		pwrmode = PORTPWRUPMODE_POE;
	}

	return pwrmode;
}

static int poemgr_bcmpoe_apply_config
(
	struct poemgr_ctx *ctx
)
{
	struct poemgr_pse_chip      *psechip       =
		poemgr_profile_pse_chip_get(ctx->profile, BCMPOE_PSE_CHIP_IDX);
	struct poemgr_port_settings *port_settings = NULL;
	struct bcm59xxx_priv        *priv          = psechip->priv;
	bcm59xxx_portpwrupmode       defpwrmode;
	int                          usedefaults   = 1;
	int                          i;
	ub2                          guard         = 0;

	/* we cannot determine what the powerbudget should be, so if none is
	 * given, shut down everything and refuse to do anything more */
	if (ctx->settings.power_budget <= 0)
	{
		bcm59xxx_set_global_port_enable(psechip, 0);  /* disable */
		return 1;
	}

	/* treat unset guard as none (0) */
	if (ctx->settings.power_guard > 0)
		guard = (ub2)ctx->settings.power_guard;

	for (i = 0; i < priv->system_info.num_pse; i++)
	{
		/* TODO: should the power limits be distributed over all PSEs? */
		if (bcm59xxx_set_global_powerbudget(psechip, i,
											(ub2)ctx->settings.power_budget,
											guard) != 0)
			return 1;
	}
	/* enable max for 802.3at class 4 PD */
	bcm59xxx_set_global_port_powerlimit(psechip, POWERLIMIT_31_2W);

	defpwrmode = poemgr_bcmpoe_pwrmode_from_str(ctx->settings.default_pwrtpe);

	/* check if there's any ports defined, if not, we can quickly apply
	 * the defaults to all ports with a single call */
	for (i = 0; i < ctx->profile->num_ports; i++)
	{
		port_settings = &ctx->ports[i].settings;

		if (port_settings->name != NULL)
		{
			/* found a defined port, stop searching */
			usedefaults = 0;
			break;
		}
	}

	/* we only use this block when there's no definition for any port,
	 * such that we not accidentially change the config for that port by
	 * setting defaults and then changing them below */
	if (usedefaults)
	{
		if (ctx->settings.default_enabled > 0)
		{
			bcm59xxx_set_global_port_enable(psechip, 1);  /* enable */
		}
		else
		{
			bcm59xxx_set_global_port_enable(psechip, 0);  /* disable */
			return 0;
		}

		/* if there's nothing specified, simply return here */
		if (ctx->settings.default_priority == NULL &&
			ctx->settings.default_pwrtpe == NULL)
		{
			return 0;
		}
	}

	for (i = 0; i < ctx->profile->num_ports; i++)
	{
		port_settings = &ctx->ports[i].settings;

		if (port_settings->disabled ||
			ctx->settings.default_enabled <= 0)
		{
			if (bcm59xxx_set_port_enable(psechip, i, 0) != 0)
				return -1;

			continue;
		}

		/* enable the port, either by config or default */
		if (!usedefaults)
		{
			if (bcm59xxx_set_port_enable(psechip, i, 1) != 0)
				return -1;
		}

		/* set power mode and budget, if there was a default it was
		 * already handled, and this would just be an override */
		if (port_settings->power > 0)
		{
			if (bcm59xxx_set_port_pwrlimittype(psechip, i,
											   PORTPWRLIMIT_USER) != 0)
				return -1;
			if (bcm59xxx_set_port_powerlimit(psechip, i,
											 port_settings->power) != 0)
				return -1;
		}
		else
		{
			if (bcm59xxx_set_port_pwrlimittype(psechip, i,
											   PORTPWRLIMIT_CLASS) != 0)
				return -1;
		}

		/* set supported power type */
		{
			bcm59xxx_portpwrupmode pwrmode = defpwrmode;
			char                  *pwrtpe;

			pwrtpe = port_settings->pwrtpe;
			if (pwrtpe != NULL)
				pwrmode = poemgr_bcmpoe_pwrmode_from_str(pwrtpe);

			if (bcm59xxx_set_port_powerupmode(psechip, i, pwrmode) != 0)
				return -1;
		}

		/* set port priority */
		if (port_settings->priority != NULL ||
			ctx->settings.default_priority != NULL)
		{
			bcm59xxx_portpriority prio;
			char                 *priority;

			priority = port_settings->priority;
			if (priority == NULL)
				priority = ctx->settings.default_priority;

			if (strcasecmp(priority, "low") == 0)
				prio = PORTPRIORITY_LOW;
			else if (strcasecmp(priority, "high") == 0)
				prio = PORTPRIORITY_HIGH;
			else if (strcasecmp(priority, "critical") == 0 ||
					 strcasecmp(priority, "crit") == 0)
				prio = PORTPRIORITY_CRIT;
			else /* anything else including what we don't grok */
				prio = PORTPRIORITY_NORM;

			if (bcm59xxx_set_port_priority(psechip, i, prio) != 0)
				return -1;
		}
	}

	return 0;
}

static int poemgr_bcmpoe_export_port_metric
(
	struct poemgr_ctx    *ctx,
	int                   port,
	struct poemgr_metric *output,
	int                   metric
)
{
	struct poemgr_pse_chip      *psechip       =
		poemgr_profile_pse_chip_get(ctx->profile, BCMPOE_PSE_CHIP_IDX);
	struct bcm59xxx_priv        *priv          = psechip->priv;

	enum metric_kinds
	{
		METRIC_AUTOPOWERUP = 0,
		METRIC_DETECTIONTYPE,
		METRIC_CLASSIFICATIONENABLE,
		METRIC_DISCONNECT,
		METRIC_POWERPAIR,

		METRIC_POWERUPMODE,
		METRIC_POWERLIMITTYPE,
		/*METRIC_POWERBUDGET, -> float, base has int power_limit */
		/* skip primary/secondary PSE, because unsure about the value */
		METRIC_PSEPOWERLIMIT,

		METRIC_VOLTAGEM,
		METRIC_CURRENTM,
		METRIC_TEMPC,
		/*METRIC_POWER, -> float, base has int power */

		METRIC_LAST
	};

	switch (metric)
	{
		/* {{{ config */
		case METRIC_AUTOPOWERUP:
		case METRIC_DETECTIONTYPE:
		case METRIC_CLASSIFICATIONENABLE:
		case METRIC_DISCONNECT:
		case METRIC_POWERPAIR:
			if (priv->ports[port].last_update_conf < time(NULL) &&
				bcm59xxx_get_port_config(psechip, port) != 0)
				return -1;
			switch (metric)
			{
				case METRIC_AUTOPOWERUP:
					output->type      = POEMGR_METRIC_BOOLEAN;
					output->name      = "auto_powerup";
					output->val_bool  = priv->ports[port].auto_powerup;
					break;
				case METRIC_DETECTIONTYPE:
					output->type      = POEMGR_METRIC_STRINGP;
					output->name      = "detection_type";
					output->val_strp  = bcm59xxx_portdetectmode_str[
											priv->ports[port].detection_type];
					break;
				case METRIC_CLASSIFICATIONENABLE:
					output->type      = POEMGR_METRIC_BOOLEAN;
					output->name      = "classification_enable";
					output->val_bool  = priv->ports[port].classification_enable;
					break;
				case METRIC_DISCONNECT:
					output->type      = POEMGR_METRIC_STRINGP;
					output->name      = "disconnect";
					output->val_strp  = bcm59xxx_portdiscontype_str[
											priv->ports[port].disconnect];
					break;
				case METRIC_POWERPAIR:
					output->type      = POEMGR_METRIC_STRINGP;
					output->name      = "power_pair";
					output->val_strp  = bcm59xxx_portpwrpair_str[
											priv->ports[port].power_pair];
					break;
			}
			break;
		/* }}} */
		/* {{{ extconfig */
		case METRIC_POWERUPMODE:
		case METRIC_POWERLIMITTYPE:
		case METRIC_PSEPOWERLIMIT:
			if (priv->ports[port].last_update_extconf < time(NULL) &&
				bcm59xxx_get_port_extconfig(psechip, port) != 0)
				return -1;
			switch (metric)
			{
				case METRIC_POWERUPMODE:
					output->type      = POEMGR_METRIC_STRINGP;
					output->name      = "power_up_mode";
					output->val_strp  = bcm59xxx_portpwrupmode_str[
											priv->ports[port].powerup_mode];
					break;
				case METRIC_POWERLIMITTYPE:
					output->type      = POEMGR_METRIC_STRINGP;
					output->name      = "power_limit_type";
					output->val_strp  = bcm59xxx_portpwrlimit_str[
											priv->ports[port].power_limit_type];
					break;
				case METRIC_PSEPOWERLIMIT:
					output->type      = POEMGR_METRIC_INT32;
					output->name      = "pse_power_limit";
					output->val_int32 =
						(int)priv->ports[port].primary_power_limit;
					break;
			}
			break;
		/* }}} */
		/* {{{ measurements */
		case METRIC_VOLTAGEM:
		case METRIC_CURRENTM:
		case METRIC_TEMPC:
			if (priv->ports[port].last_update_measure < time(NULL) &&
				bcm59xxx_get_port_measurements(psechip, port) != 0)
				return -1;
			switch (metric)
			{
				case METRIC_VOLTAGEM:
					output->type      = POEMGR_METRIC_FLOAT;
					output->name      = "voltage_mv";
					output->val_float = priv->ports[port].voltage_mv;
					break;
				case METRIC_CURRENTM:
					output->type      = POEMGR_METRIC_INT32;
					output->name      = "current_ma";
					output->val_float = priv->ports[port].current_ma;
					break;
				case METRIC_TEMPC:
					output->type      = POEMGR_METRIC_FLOAT;
					output->name      = "temperature_c";
					output->val_float = priv->ports[port].temperature_c;
					break;
			}
			break;
		/* }}} */
		case METRIC_LAST:
		default:
			output->type = POEMGR_METRIC_END;
			break;
	}

	return 0;
}

static int bcm59xxx_export_metric
(
	struct poemgr_pse_chip *psechip,
	struct poemgr_metric   *output,
	int                     metric
)
{
	struct bcm59xxx_priv        *priv          = psechip->priv;

	enum metric_kinds
	{
		METRIC_DEVICEVER = 0,
		METRIC_MCUTYPE,
		/* system status can change, and we don't re-poll for it */

		METRIC_POWERCONSUMED,
		METRIC_POWERBUDGET,
		/*METRIC_HIGHPOWER, what is this? */
		METRIC_HYSTERESIS,

		METRIC_LAST
	};

	switch (metric)
	{
		/* {{{ system_info */
		case METRIC_DEVICEVER:
			output->type      = POEMGR_METRIC_STRINGP;
			output->name      = "version";
			output->val_strp  = priv->system_info.version_str;
			break;
		case METRIC_MCUTYPE:
			output->type      = POEMGR_METRIC_STRINGP;
			output->name      = "MCU";
			output->val_strp  = priv->system_info.mcu_type_str;
			break;
		/* }}} */
		/* {{{ powerstats */
		case METRIC_POWERCONSUMED:
		case METRIC_POWERBUDGET:
		case METRIC_HYSTERESIS:
			if (priv->power.last_update_power < time(NULL) &&
				bcm59xxx_get_global_powerstats(psechip) != 0)
				return -1;
			switch (metric)
			{
				case METRIC_POWERCONSUMED:
					output->type      = POEMGR_METRIC_FLOAT;
					output->name      = "power_consumed";
					output->val_float = priv->power.consumed;
					break;
				case METRIC_POWERBUDGET:
					output->type      = POEMGR_METRIC_FLOAT;
					output->name      = "power_budget";
					output->val_float = priv->power.budget;
					break;
				case METRIC_HYSTERESIS:
					output->type      = POEMGR_METRIC_FLOAT;
					output->name      = "gb_hysteresis";
					output->val_float = priv->power.gb_hysteresis;
					break;
			}
			break;
		/* }}} */
		case METRIC_LAST:
		default:
			output->type = POEMGR_METRIC_END;
			break;
	}

	return 0;
}

struct poemgr_profile poemgr_profile_bcmpoe = {
	.name                 = "bcm59xxx",
	.num_ports            = 0,  /* init will set this */
	.num_pse_chips        = BCMPOE_PSE_NUM_CHIPS,  /* handled internally */
	.init                 = &poemgr_bcmpoe_init_chip,
	.destroy              = &poemgr_bcmpoe_deinit_chip,
	.ready                = &poemgr_bcmpoe_ready,
	.enable               = &poemgr_bcmpoe_enable_chip,
	.disable              = &poemgr_bcmpoe_disable_chip,
	.apply_config         = &poemgr_bcmpoe_apply_config,
	.update_port_status   = &poemgr_bcmpoe_update_port_status,
	.export_port_metric   = &poemgr_bcmpoe_export_port_metric,
	.update_input_status  = &poemgr_bcmpoe_update_input_status,
	.update_output_status = &poemgr_bcmpoe_update_output_status,
};

/* vim: set ts=4 sw=4 noexpandtab foldmethod=marker: */
