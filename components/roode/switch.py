import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import switch
from esphome.const import ENTITY_CATEGORY_CONFIG

from . import Roode, CONF_ROODE_ID, roode_ns

DEPENDENCIES = ["roode"]

CONF_DOOR_REJECT_BELOW_MIN = "door_reject_below_min"
CONF_REJECT_TIMED_OUT = "reject_timed_out"
CONF_RESCUE_PUSHED_ENTRY = "rescue_pushed_entry"

RoodeDoorBelowMinSwitch = roode_ns.class_("RoodeDoorBelowMinSwitch", switch.Switch, cg.Component)
RoodeRejectTimedOutSwitch = roode_ns.class_("RoodeRejectTimedOutSwitch", switch.Switch, cg.Component)
RoodeRescuePushedEntrySwitch = roode_ns.class_("RoodeRescuePushedEntrySwitch", switch.Switch, cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_ROODE_ID): cv.use_id(Roode),
        # door_filter.reject_below_min from Home Assistant; a state changed there is stored on the device
        cv.Optional(CONF_DOOR_REJECT_BELOW_MIN): switch.switch_schema(
            RoodeDoorBelowMinSwitch,
            block_inverted=True,
            default_restore_mode="RESTORE_DEFAULT_OFF",
            entity_category=ENTITY_CATEGORY_CONFIG,
            icon="mdi:door-closed-lock",
        ).extend(cv.COMPONENT_SCHEMA),
        # reject_timed_out from Home Assistant; a state changed there is stored on the device
        cv.Optional(CONF_REJECT_TIMED_OUT): switch.switch_schema(
            RoodeRejectTimedOutSwitch,
            block_inverted=True,
            default_restore_mode="RESTORE_DEFAULT_OFF",
            entity_category=ENTITY_CATEGORY_CONFIG,
            icon="mdi:timer-off-outline",
        ).extend(cv.COMPONENT_SCHEMA),
        # door_filter.rescue_pushed_entry from Home Assistant; a state changed there is stored on the device
        cv.Optional(CONF_RESCUE_PUSHED_ENTRY): switch.switch_schema(
            RoodeRescuePushedEntrySwitch,
            block_inverted=True,
            default_restore_mode="RESTORE_DEFAULT_OFF",
            entity_category=ENTITY_CATEGORY_CONFIG,
            icon="mdi:door-open",
        ).extend(cv.COMPONENT_SCHEMA),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_ROODE_ID])
    if CONF_DOOR_REJECT_BELOW_MIN in config:
        conf = config[CONF_DOOR_REJECT_BELOW_MIN]
        var = await switch.new_switch(conf)
        await cg.register_component(var, conf)
        cg.add(var.set_roode(hub))
    if CONF_REJECT_TIMED_OUT in config:
        conf = config[CONF_REJECT_TIMED_OUT]
        var = await switch.new_switch(conf)
        await cg.register_component(var, conf)
        cg.add(var.set_roode(hub))
    if CONF_RESCUE_PUSHED_ENTRY in config:
        conf = config[CONF_RESCUE_PUSHED_ENTRY]
        var = await switch.new_switch(conf)
        await cg.register_component(var, conf)
        cg.add(var.set_roode(hub))
