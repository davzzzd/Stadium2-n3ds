#ifndef PSR_DIAGNOSTIC_OPTIONS_H
#define PSR_DIAGNOSTIC_OPTIONS_H
/* Archived diagnostic tools are opt-in for temporary investigation builds.
 * Audio task snapshots used for playback are independent of these options. */
#ifndef PSR_ENABLE_MANUAL_DUMPS
#define PSR_ENABLE_MANUAL_DUMPS 1
#endif
#ifndef PSR_ENABLE_MASK_DIAG
#define PSR_ENABLE_MASK_DIAG 0
#endif
#ifndef PSR_ENABLE_MASK_ORDER_DIAG
#define PSR_ENABLE_MASK_ORDER_DIAG 0
#endif
#ifndef PSR_ENABLE_EXTENDED_DUMPS
#define PSR_ENABLE_EXTENDED_DUMPS 0
#endif
#ifndef PSR_ENABLE_WAV_HISTORY
#define PSR_ENABLE_WAV_HISTORY 0
#endif
#ifndef PSR_ENABLE_EVENT_TIMELINE
#define PSR_ENABLE_EVENT_TIMELINE 0
#endif
#endif
