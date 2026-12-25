#include <stddef.h>

#include "umbra/c_api/abi.h"
#include "umbra/c_api/c_api.h"

int main(void) {
  const lux_status status = lux_ui_create(0, NULL, NULL);
  return status == LUX_STATUS_OK;
}
