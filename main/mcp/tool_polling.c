#include "device_mcp_internal.h"

#include <string.h>

#include "config.h"

esp_err_t
mcp_tool_set_poll_interval(const esp_mcp_property_list_t *properties, esp_mcp_tool_result_t *result)
{
    const char *name = esp_mcp_property_list_get_property_string(properties, "source");
    int         seconds = esp_mcp_property_list_get_property_int(properties, "seconds");
    if (!name || seconds <= 0) {
        return ESP_ERR_INVALID_ARG;
    }
    for (config_poll_source_t source = 0; source < CONFIG_POLL_COUNT; ++source) {
        if (strcmp(name, config_poll_source_name(source)) != 0) {
            continue;
        }
        cJSON *json = cJSON_CreateObject();
        bool   ok = json && cJSON_AddStringToObject(json, "source", name)
                  && cJSON_AddNumberToObject(json, "seconds", seconds) && cJSON_AddBoolToObject(json, "saved", true);
        if (!ok) {
            cJSON_Delete(json);
            return ESP_ERR_NO_MEM;
        }
        esp_err_t err = config_set_poll_interval(source, (uint32_t)seconds);
        if (err != ESP_OK) {
            cJSON_Delete(json);
            return err;
        }
        return mcp_send_json(result, json, true);
    }
    return ESP_ERR_INVALID_ARG;
}
