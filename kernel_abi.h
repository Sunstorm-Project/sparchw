#ifndef SST_SOLARIS7_KERNEL_ABI_H
#define SST_SOLARIS7_KERNEL_ABI_H
/* Solaris 7 kernel headers expect these under GCC, but gate the native
 * typedefs on the old Sun compiler's long-long feature macros. */
typedef long long int64_t;
typedef unsigned long long uint64_t;
#endif
