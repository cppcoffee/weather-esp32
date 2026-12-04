#include "device_mcp_internal.h"

#include "audio.h"
#include "net_time.h"
#include "voice.h"

esp_err_t
mcp_tool_set_volume(const esp_mcp_property_list_t *properties, esp_mcp_tool_result_t *result)
{
    int       volume = esp_mcp_property_list_get_property_int(properties, "volume");
    esp_err_t err = audio_set_volume(volume);
    if (err != ESP_OK) {
        return err;
    }
    cJSON *json = cJSON_CreateObject();
    bool   ok = json && cJSON_AddNumberToObject(json, "volume", volume) && cJSON_AddBoolToObject(json, "saved", true)
              && mcp_add_timestamp(json, "applied_at", net_synchronized_time(), 0);
    return mcp_send_json(result, json, ok);
}

esp_err_t
mcp_tool_queue_music(const esp_mcp_property_list_t *properties, esp_mcp_tool_result_t *result)
{
    const char *id = esp_mcp_property_list_get_property_string(properties, "id");
    esp_err_t   err = esp_mcp_tool_result_add_text(result, "{\"queued\":true}");
    return err == ESP_OK ? voice_request_music(id) : err;
}
