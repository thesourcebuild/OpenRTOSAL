/* OpenRTOSAL's ThreadX adapter on ThreadX's Linux port: 0.4.0's features (X09-X13), run by
 * main.c's controller. */
#ifndef RTOSAL_THREADX_LINUX_TEST_FEATURES_H
#define RTOSAL_THREADX_LINUX_TEST_FEATURES_H

#include "tx_api.h"

/* In tx_application_define(): creates the objects X09-X13 check there. */
void features_define(TX_BYTE_POOL *pool);

/* From the controller (a thread made with tx_thread_create(), priority 15): runs X09-X13 and
 * adds its checks and failures to the counts. */
void features_run(TX_BYTE_POOL *pool, int *checks, int *failures);

#endif /* RTOSAL_THREADX_LINUX_TEST_FEATURES_H */
