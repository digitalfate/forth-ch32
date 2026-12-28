// package.h - packages: files for one unit of a device in one file
#ifndef PACKAGE_H
#define PACKAGE_H

int pack_files(const char *name, char **files, int count);      // ffs -p
int show_package(const char *name);                             // ffs -t

#endif /* PACKAGE_H */
