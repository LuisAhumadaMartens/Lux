#ifndef LUX_CONFORMANCE_DRIVER_H_
#define LUX_CONFORMANCE_DRIVER_H_

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint64_t lux_conformance_driver;

int32_t lux_conformance_driver_create(lux_conformance_driver* driver);
int32_t lux_conformance_driver_attach(lux_conformance_driver driver,
                                      uint64_t player);
int32_t lux_conformance_driver_step(lux_conformance_driver driver,
                                    const char* action, size_t action_size,
                                    double argument);
int32_t lux_conformance_driver_destroy(lux_conformance_driver driver);

#ifdef __cplusplus
}
#endif

#endif
