// modbus.h - requests of the Modbus master, the same for the host and for the chip.
// The platform brings the frames: Modbus TCP in net_linux.c, Modbus RTU in hal_ch32.c.
// A PDU is a function code and its data, without the address and the checksum.
// fcl includes this file too.
#ifndef MODBUS_H
#define MODBUS_H

#include <stdint.h>

#define MB_PDU_MAX          253

// Exception codes. The answer is: function | MB_ERROR, code
#define MB_ERROR            0x80
#define MB_BAD_FUNCTION     0x01
#define MB_BAD_ADDRESS      0x02
#define MB_BAD_VALUE        0x03
#define MB_FAILED           0x04                // the word of the register has an error
#define MB_BUSY             0x06                // the VM does not come to it, ask again
#define MB_NO_DEVICE        0x0B                // from a gateway: nobody has this address
#define MB_BAD_FLASH        0x10                // our own: MB_IMAGE_START does not know the flash chip
#define MB_LOCKED           0x11                // our own: the board is in service, see MB_KEY
#define MB_BAD_KEY          0x12                // our own: a wrong code in MB_KEY_OPEN

// The console. A device cannot speak first, so the master asks all the time.
//   request: MB_TERMINAL, bytes after this one, number, keys
//   answer:  MB_TERMINAL, bytes after this one, number, keys taken, flags, text
// The number is 1..255 and changes with every request. The same number again means that
// the answer was lost: the keys are not taken twice, the same text goes out once more.
// Number 0 begins a session, it has no keys. The text is kept until the next number.
#define MB_TERMINAL         0x41
#define MB_TERM_REQUEST     3                   // bytes before the keys
#define MB_TERM_ANSWER      5                   // bytes before the text
#define MB_TERM_IDLE        0x01                // all is done, the VM waits for a key
#define MB_TERM_BREAK       0x03                // key Ctrl-C, works at once
#define MB_TERM_REDRAW      0x0C                // key Ctrl-L: show the prompt again. Words do not see it

// The number of a register is the number of a unit: [20,1] is 0x1401, [0,0] is the VM itself.
// Read of one register runs the word get ( -- x ) of the unit, write runs set ( x -- )
//   read:  MB_READ, register 2, 0, 1. The answer: MB_READ, 2, value 2
//   write: MB_WRITE, register 2, value 2. The answer is the same
#define MB_READ             0x03
#define MB_READ_ANSWER      4
#define MB_WRITE            0x06
#define MB_WRITE_SIZE       5
#define MB_REG_RESET        0x0000              // MB_RESET_KEY = BYE, even if a word hangs
#define MB_RESET_KEY        0xB007
#define MB_BOOT_KEY         0xB008              // the same, then the bootstrap waits for an image
// Read of register 0 gives the first half of VM_VERSION, major and minor, of register 1 the patch.
// The VM and the bootstrap answer at once
#define MB_REG_VERSION      0x0000
#define MB_REG_IMAGE        0x0002              // and 0x0003, the version in the superblock
#define MB_REG_START        0x0004              // why the device has started, HAL_START_ in hal.h
#define MB_REG_FAILURES     0x0005              // how many since power-on
#define MB_REG_TASKS_OFF    0x0006              // 1: too many failures, INIT.SYS is not used
#define MB_REG_STACK        0x0007              // bytes of the C stack never used since the start
#define MB_REG_SERVICE      0x0008              // only to read, one of these:
#define MB_SERVICE_NONE     0
#define MB_SERVICE          1                   // closed
#define MB_SERVICE_JUMPER   2                   // the board has started with the jumper: not closed
#define MB_SERVICE_OPEN     3                   // the key has opened it

// A new image of the flash, only in the bootstrap, else error MB_BAD_FUNCTION.
//   request: MB_IMAGE, what to do, number 4, data
//   answer:  MB_IMAGE, what to do, only for START: number 4, size of the flash chip
// START changes nothing in the flash, the master fits the image to its size then. ERASE is
// for one sector, the first one must be 0 with the superblock. WRITE checks the data after it, they must not
// cross a page. END has no number, the VM starts. Any request may be repeated
#define MB_IMAGE            0x42
#define MB_IMAGE_ANSWER     2
#define MB_IMAGE_DATA       6                   // bytes before the data, the answer of START
#define MB_IMAGE_START      0                   // number: size of the image
#define MB_IMAGE_ERASE      1                   // number: address
#define MB_IMAGE_WRITE      2                   // number: address
#define MB_IMAGE_END        3

// A file for the filesystem, any bytes. The VM does it between two keys, as registers.
//   request: MB_FILE, what to do, number 4, data. The answer: MB_FILE, what to do
// The data of START is the name, [20,1]app.pkg. WRITE: number is the place of the data, they
// go one after another. END: number is the length, now the file replaces the old one.
// The last request may be repeated. MB_FAILED: begin with START, the console has the reason
#define MB_FILE             0x43
#define MB_FILE_ANSWER      2
#define MB_FILE_DATA        6                   // bytes before the data
#define MB_FILE_PART        128                 // of data in one request
#define MB_FILE_PDU         (MB_FILE_DATA + MB_FILE_PART)
#define MB_FILE_START       0
#define MB_FILE_WRITE       1
#define MB_FILE_END         2

// Which boards are on the line, and their addresses. A board is known by the UUID of its chip, so
// it works with equal addresses too. Requests to MB_ANY go to every board:
//   request: MB_NODE, what to do, UUID 8, one more byte for FIND and ADDRESS
//   FIND:    the byte is the number of bits, 0..64. Every board whose UUID begins with these
//            bits, high bit first, sends one byte 0 and no frame: together they do no harm
//   MUTE:    the board with this UUID answers no FIND any more. The answer: MB_NODE, MUTE, address
//   ADDRESS: the byte is its new address, it stays without power. The answer: MB_NODE, ADDRESS,
//            the new address, but in a frame with the address of the request
//   WAKE:    without UUID, ends all MUTE. No answer
// MUTE and ADDRESS also work with the address of the board, and one more:
//   WHO:     without UUID. The answer: MB_NODE, WHO, UUID 8
#define MB_ANY              248                 // free for this by the standard
#define MB_ADDRESS_MAX      247
#define MB_NODE             0x44
#define MB_NODE_ID          2                   // place of the UUID
#define MB_ID_SIZE          8
#define MB_NODE_SIZE        (MB_NODE_ID + MB_ID_SIZE)   // the answer of WHO
#define MB_NODE_ANSWER      3
#define MB_NODE_FIND        0
#define MB_NODE_MUTE        1
#define MB_NODE_ADDRESS     2
#define MB_NODE_WAKE        3
#define MB_NODE_WHO         4

// In service only registers, versions, search and restart work. The console, files, the image and
// a new address need the key of the board, 16 bytes. The board keeps it without power. The key
// goes over the line only once, in ON. Later the board gives a new number each time and the master
// answers with its code, mac.h: the block is the number, then the words 0 and MB_KEY_CODE.
//   request: MB_KEY, what to do, data. The answer: MB_KEY, what to do
//   ASK:     the answer has two more fields: state as in MB_REG_SERVICE, number 8
//   OPEN:    the data is the first 8 bytes of the code. Every number is good for one try
//   CLOSE:   ends OPEN. MB_OPEN_MS without a request that needs the key do it too
//   ON, OFF: the data of ON is the key. In service both work only with the jumper: somebody must
//            come to the board
#define MB_KEY              0x45
#define MB_KEY_ASK          0
#define MB_KEY_OPEN         1
#define MB_KEY_CLOSE        2
#define MB_KEY_ON           3
#define MB_KEY_OFF          4
#define MB_KEY_ANSWER       2
#define MB_KEY_NUMBER       3                   // place of the number in the answer of ASK
#define MB_KEY_PART         8                   // bytes of the number and of the code
#define MB_KEY_SIZE         16
#define MB_KEY_CODE         1                   // the last word of the block
#define MB_KEY_NEXT         2                   // the same, for the next number
#define MB_OPEN_MS          10000

// A register for the VM
typedef struct {
    uint16_t number;
    uint16_t value;
    uint8_t  write;
    uint8_t  file;                              // it is MB_FILE, take it with mb_file()
} mb_reg_t;

// Takes a request, puts the answer to the same buffer of MB_PDU_MAX bytes, returns its
// length. It may work in an interrupt: the platform must not let the functions of this
// file interrupt each other.
// 0: a word of the VM must give the answer. The platform keeps the buffer and asks
// mb_answer() for the length, 0 again: not yet. If the master cannot wait any longer,
// mb_late() makes the answer
int  mb_request(uint8_t *pdu, int len);
int  mb_answer(uint8_t *pdu);
int  mb_late(uint8_t *pdu);
int  mb_error(uint8_t *pdu, uint8_t code);
// The same for a request to MB_ANY. 0: no answer
#define MB_PULSE            (-1)                // only one byte 0, no frame
int  mb_any(uint8_t *pdu, int len);
// Not 0: send the answer, then call hal_reset(), for MB_RESET_BOOT with 1
#define MB_RESET_BOOT       2
int  mb_reset(void);
int  mb_locked(void);                           // in service, not open

// The side of the VM, for hal_reg_take() and hal_reg_done()
int  mb_waits(void);                            // hal_key() must return then: a register or Ctrl-L
int  mb_take(mb_reg_t *r);                      // 0: nothing to do
int  mb_file(uint8_t *pdu, int size);           // copies size bytes of the request, returns its length. At
                                                // once after mb_take(): its buffer does not change yet
void mb_done(uint8_t code, uint16_t value);     // code 0: all is right

// The other side of the console, for hal_key() and the output of the platform
int  term_put(uint8_t c);                       // 0: no place, wait for the master
int  term_get(void);                            // -1: no keys
int  term_keys(void);                           // how many keys wait
int  term_unread(void);                         // text that the master has not taken yet
int  term_room(int n);                          // n characters go out without waiting
void term_wait(int on);                         // the VM waits for a key
int  term_human(void);                          // fcl term with a keyboard, not a script
int  term_redraw(void);                         // was there Ctrl-L, only once

#endif /* MODBUS_H */
