// bootstrap.h - a new flash image through Modbus, when there is no good one or the master asks.
// The VM does not run then, so the image may be replaced as a whole.
#ifndef BOOTSTRAP_H
#define BOOTSTRAP_H

#include <stdint.h>

void boot_run(void);                            // returns when the master has sent the image
int  boot_active(void);
int  boot_request(uint8_t *pdu, int len);       // MB_IMAGE, see modbus.h

#endif /* BOOTSTRAP_H */
