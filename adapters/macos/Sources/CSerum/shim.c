/* Ensures the CSerum target produces an object file; the real symbols live in Vendor/libserum.a. */
#include "serum.h"
int serum_cserum_shim_anchor(void) { return (int)serum_protocol_version; }
