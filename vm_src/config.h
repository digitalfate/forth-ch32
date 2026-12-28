// config.h - parts of the VM that can be left out
#ifndef CONFIG_H
#define CONFIG_H

// 0: no : ; CREATE , DOES> CONSTANT LOAD, the words are compiled on the host.
// It saves RAM on CH32V006
#ifndef COMPILER
#define COMPILER    1
#endif

// 1: the platform has pins with numbers, PIN-MODE PIN! PIN@ work there. A chip whose registers
// are in the memory needs only @ and !
#ifndef PINS
#define PINS        0
#endif

// Version of the VM in one number: major 8 bits, minor 8, patch 16. A package may need it.
// While major is 0, another minor number means another VM. See lib/install.fs
#define VM_VERSION  0x00020003U                 // 0.2.3

#endif /* CONFIG_H */
