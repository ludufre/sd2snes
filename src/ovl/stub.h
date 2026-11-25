/* The veneers' macros (src/ovl/stub<N>.c, one file per card overlay; see ovl.h).
   A veneer loads its overlay and calls the entry, or answers what the function itself
   answers when it cannot do its job (ovl/ovlentries.py checks every veneer against the
   overlay's entries: the function named OVL<N>_RENAME[i] calls entry i of overlay N).
     V(M<N>, i, type, args...)        void entry
     R(M<N>, i, type, fail, args...)  entry returning r (declared by the veneer), fail = the
                                      answer without the overlay
   or by hand: if(ovl_enter(M<N>)) { ((type)E(i))(args); ovl_depth--; ... }  */
#ifndef OVL_STUB_H
#define OVL_STUB_H
#include "../ovl.h"

#define E(i) (OVL_HDR->entry[i])
#define V(o, i, T, ...) do { if(ovl_enter(o)) { ((T)E(i))(__VA_ARGS__); ovl_depth--; } } while(0)
#define R(o, i, T, fail, ...) do { if(!ovl_enter(o)) return (fail); r = ((T)E(i))(__VA_ARGS__); ovl_depth--; return r; } while(0)
#define M1 1
#define M2 2
#define M3 3
#define M4 4
#define M5 5
#define M6 6
#define M7 7
#define M8 8

typedef void (*fv_t)(void);
typedef void (*fs_t)(const char *);
#endif
