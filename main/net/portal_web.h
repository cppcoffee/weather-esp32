#ifndef __PORTAL_WEB_H__
#define __PORTAL_WEB_H__

#include <stdbool.h>

#include "esp_err.h"

// Starts the captive-portal HTTP server and registers all portal routes.
esp_err_t portal_web_start(void);

// Returns true if the /save handler stores credentials before the timeout.
bool portal_web_wait(unsigned timeout_ms);

// Stops the captive-portal HTTP server.
void portal_web_stop(void);

#endif
