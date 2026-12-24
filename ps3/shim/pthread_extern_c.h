/* pthread-emb's <pthread.h> has no extern "C" guard. Force-include this in
   C++ sources that use pthreads so the calls link against the C library. */
#ifdef __cplusplus
extern "C" {
#include <pthread.h>
}
#endif
