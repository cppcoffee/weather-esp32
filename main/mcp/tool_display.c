#include "device_mcp_internal.h"

#include <string.h>

esp_err_t
mcp_tool_set_display_page(const esp_mcp_property_list_t *properties, esp_mcp_tool_result_t *result)
{
    const char   *name = esp_mcp_property_list_get_property_string(properties, "page");
    device_page_t page;
    if (name && strcmp(name, "daily") == 0) {
        page = DEVICE_PAGE_DAILY;
    } else if (name && strcmp(name, "hourly") == 0) {
        page = DEVICE_PAGE_HOURLY;
    } else if (name && strcmp(name, "next") == 0) {
        page = DEVICE_PAGE_NEXT;
    } else {
        return ESP_ERR_INVALID_ARG;
    }

    cJSON *json = cJSON_CreateObject();
    cJSON *queued = json ? cJSON_AddBoolToObject(json, "queued", false) : NULL;
    if (!queued || !cJSON_AddStringToObject(json, "page", name)) {
        cJSON_Delete(json);
        return ESP_ERR_NO_MEM;
    }
    cJSON_SetBoolValue(queued, app_queue_display_page(page));
    return mcp_send_json(result, json, true);
}
