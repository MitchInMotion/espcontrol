from esphome import automation
import esphome.codegen as cg
from esphome.components.http_request import CONF_HTTP_REQUEST_ID, HttpRequestComponent
import esphome.config_validation as cv
from esphome.const import CONF_ID

AUTO_LOAD = ["json"]
DEPENDENCIES = ["http_request"]
CODEOWNERS = ["@jtenniswood"]

CONF_URL = "url"
CONF_USER_AGENT = "user_agent"
CONF_MAX_LINES = "max_lines"
CONF_MAX_RESPONSE_BYTES = "max_response_bytes"
CONF_DEBOUNCE = "debounce"
CONF_MIN_INTERNAL_HEAP = "min_internal_heap"
CONF_ON_RESULT = "on_result"

lyrics_fetch_ns = cg.esphome_ns.namespace("lyrics_fetch")
LyricsFetch = lyrics_fetch_ns.class_("LyricsFetch", cg.Component)

LYRICS_FETCH_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_ID): cv.declare_id(LyricsFetch),
        cv.GenerateID(CONF_HTTP_REQUEST_ID): cv.use_id(HttpRequestComponent),
        cv.Optional(CONF_URL, default="https://lrclib.net/api/get"): cv.url,
        cv.Optional(CONF_USER_AGENT, default="EspControl"): cv.string,
        cv.Optional(CONF_MAX_LINES, default=250): cv.int_range(10, 1000),
        cv.Optional(CONF_MAX_RESPONSE_BYTES, default=32768): cv.int_range(
            1024, 262144
        ),
        cv.Optional(
            CONF_DEBOUNCE, default="1500ms"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_MIN_INTERNAL_HEAP, default=20480): cv.int_range(0, 131072),
        cv.Optional(CONF_ON_RESULT): automation.validate_automation({}),
    }
).extend(cv.COMPONENT_SCHEMA)


def _consume_sockets(config):
    """Reserve one outbound HTTP socket for the lyrics fetcher."""
    try:
        from esphome.components import socket
    except ImportError:
        return config

    consume_sockets = getattr(socket, "consume_sockets", None)
    if consume_sockets is not None:
        fetch_id = getattr(config[CONF_ID], "id", str(config[CONF_ID]))
        consume_sockets(1, f"lyrics_fetch_{fetch_id}")(config)
    return config


CONFIG_SCHEMA = cv.All(LYRICS_FETCH_SCHEMA, _consume_sockets)

_CALLBACK_AUTOMATIONS = (
    automation.CallbackAutomation(
        CONF_ON_RESULT, "add_on_result_callback", [(bool, "found")]
    ),
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await cg.register_parented(var, config[CONF_HTTP_REQUEST_ID])

    cg.add(var.set_base_url(config[CONF_URL]))
    cg.add(var.set_user_agent(config[CONF_USER_AGENT]))
    cg.add(var.set_max_lines(config[CONF_MAX_LINES]))
    cg.add(var.set_max_response_bytes(config[CONF_MAX_RESPONSE_BYTES]))
    cg.add(var.set_debounce_ms(config[CONF_DEBOUNCE].total_milliseconds))
    cg.add(var.set_min_internal_heap(config[CONF_MIN_INTERNAL_HEAP]))

    await automation.build_callback_automations(var, config, _CALLBACK_AUTOMATIONS)
