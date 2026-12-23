#include "umbra/c_api/c_api.h"

lux_status (*volatile lux_theme_player_entry)(lux_handle, const lux_ui_config*,
                                              lux_ui_handle*);

int main(void) {
  lux_theme_player_entry = lux_ui_create;
  return 0;
}
