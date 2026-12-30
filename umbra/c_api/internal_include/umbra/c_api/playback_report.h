#ifndef UMBRA_C_API_PLAYBACK_REPORT_H_
#define UMBRA_C_API_PLAYBACK_REPORT_H_

#include <stddef.h>
#include <stdint.h>

#include "umbra/c_api/c_api.h"

extern "C" {

lux_status lux_web_playback_report_enable(lux_handle player, uint8_t enabled);
lux_status lux_web_playback_report_read(lux_handle player, char* json,
                                        size_t* json_size);
}

#endif
