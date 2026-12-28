// net_linux.h - the VM of the host as a Modbus TCP device, option -l
#ifndef NET_LINUX_H
#define NET_LINUX_H

#include "modbus.h"

// where: "port" or "ip:port". From now on stdout goes to the master. 0 on success
// uuid: 16 hex digits or NULL, all 0 then
int net_start(const char *where, int address, const char *uuid);
int net_active(void);

// The program begins again with the same options and the same port, the clients must connect
// once more. Returns only after an error. In the new one net_restarted() is 1
void net_restart(char **argv);
int  net_restarted(void);

// As hal_key(), hal_key_ready(), hal_redraw() and hal_reg_...()
int net_key(int timeout_ms);
int net_key_ready(void);
int net_human(void);
int net_room(int n);
int net_redraw(void);
int net_reg_take(mb_reg_t *r);
void net_reg_done(uint8_t code, uint16_t value);

#endif /* NET_LINUX_H */
