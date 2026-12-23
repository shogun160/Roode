from typing import OrderedDict

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import number
from esphome.const import (
    CONF_ICON,
    CONF_MAX_VALUE,
    CONF_RESTORE_VALUE,
    ENTITY_CATEGORY_CONFIG,
)
from esphome.cpp_generator import MockObj

from ..persisted_number import PERSISTED_NUMBER_SCHEMA, new_persisted_number
from . import Roode, CONF_ROODE_ID, roode_ns

DEPENDENCIES = ["roode"]
AUTO_LOAD = ["number", "persisted_number"]

CONF_PEOPLE_COUNTER = "people_counter"

Setting = roode_ns.enum("Setting", is_class=True)
RoodeSettingNumber = roode_ns.class_("RoodeSettingNumber", number.Number, cg.Component)

# key: (enum member, min, max, step, unit, icon)
SETTINGS = {
    "min_entry": ("MinEntry", 0, 4000, 10, "mm", "mdi:arrow-collapse-down"),
    "max_entry": ("MaxEntry", 0, 4000, 10, "mm", "mdi:arrow-collapse-up"),
    "min_exit": ("MinExit", 0, 4000, 10, "mm", "mdi:arrow-collapse-down"),
    "max_exit": ("MaxExit", 0, 4000, 10, "mm", "mdi:arrow-collapse-up"),
    "door_min_duration": ("DoorMinDuration", 0, 2000, 10, "ms", "mdi:door"),
    "below_min_max_duration": ("BelowMinMaxDuration", 0, 10000, 50, "ms", "mdi:timer-sand"),
}


def _setting_schema(unit: str, icon: str):
    return number.number_schema(
        RoodeSettingNumber,
        icon=icon,
        unit_of_measurement=unit,
        entity_category=ENTITY_CATEGORY_CONFIG,
    ).extend(
        {
            # a value set in Home Assistant is kept across reboots and wins over the YAML value
            cv.Optional(CONF_RESTORE_VALUE, default=True): cv.boolean,
        }
    ).extend(cv.COMPONENT_SCHEMA)


CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_ROODE_ID): cv.use_id(Roode),
        cv.Optional(CONF_PEOPLE_COUNTER): PERSISTED_NUMBER_SCHEMA.extend(
            {
                cv.Optional(CONF_ICON, default="mdi:counter"): cv.icon,  # new default
                cv.Optional(CONF_MAX_VALUE, 10): cv.int_range(-128, 128),
            }
        ),
        **{
            cv.Optional(key): _setting_schema(unit, icon)
            for key, (_, _, _, _, unit, icon) in SETTINGS.items()
        },
    }
)


async def setup_people_counter(config: OrderedDict, hub: MockObj):
    counter = await new_persisted_number(
        config, min_value=0, step=1, max_value=config[CONF_MAX_VALUE]
    )
    cg.add(hub.set_people_counter(counter))


async def to_code(config: OrderedDict):
    hub = await cg.get_variable(config[CONF_ROODE_ID])
    if CONF_PEOPLE_COUNTER in config:
        await setup_people_counter(config[CONF_PEOPLE_COUNTER], hub)
    for key, (member, min_v, max_v, step, _, _) in SETTINGS.items():
        if key not in config:
            continue
        conf = config[key]
        var = await number.new_number(conf, min_value=min_v, max_value=max_v, step=step)
        await cg.register_component(var, conf)
        cg.add(var.set_roode(hub))
        cg.add(var.set_setting(getattr(Setting, member)))
        cg.add(var.set_restore_value(conf[CONF_RESTORE_VALUE]))
