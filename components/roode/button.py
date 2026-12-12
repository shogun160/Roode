import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import button
from esphome.const import ENTITY_CATEGORY_CONFIG

from . import Roode, CONF_ROODE_ID, roode_ns

DEPENDENCIES = ["roode"]

CONF_SAVE_DEFAULTS = "save_settings_as_default"
CONF_RESET_DEFAULTS = "reset_settings_to_default"

RoodeSaveDefaultsButton = roode_ns.class_("RoodeSaveDefaultsButton", button.Button)
RoodeResetDefaultsButton = roode_ns.class_("RoodeResetDefaultsButton", button.Button)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_ROODE_ID): cv.use_id(Roode),
        # stores min/max per zone and the door filter as defaults (flash, only when pressed)
        cv.Optional(CONF_SAVE_DEFAULTS): button.button_schema(
            RoodeSaveDefaultsButton,
            entity_category=ENTITY_CATEGORY_CONFIG,
            icon="mdi:content-save-cog",
        ),
        # applies the stored defaults, or the YAML values if nothing was stored
        cv.Optional(CONF_RESET_DEFAULTS): button.button_schema(
            RoodeResetDefaultsButton,
            entity_category=ENTITY_CATEGORY_CONFIG,
            icon="mdi:restore",
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_ROODE_ID])
    for key in (CONF_SAVE_DEFAULTS, CONF_RESET_DEFAULTS):
        if key in config:
            var = await button.new_button(config[key])
            cg.add(var.set_roode(hub))
