#ifndef PANTILT_MOUNT_IOCTL_H
#define PANTILT_MOUNT_IOCTL_H

#include <linux/ioctl.h>
#include <linux/types.h>

struct pantilt_pos {
	__s32 pan_cdeg;
	__s32 tilt_cdeg;
};

struct pantilt_state {
	__s32 pan_cdeg;
	__s32 tilt_cdeg;
	__u32 timestamp_ms;
	__u16 status;         /* PT_STATUS_* */
	__u16 sequence;       /* detects stale or dropped telemetry */
	__u32 reserved[4];    /* zero; room to grow */
};

struct pantilt_speed {
	__s32 pan_step_cdeg;
	__s32 tilt_step_cdeg;
};

#define PANTILT_SPEED_MIN_CDEG 1
#define PANTILT_SPEED_MAX_CDEG 150

#define PANTILT_MAGIC 0xF6

#define PANTILT_ENABLE   _IO(PANTILT_MAGIC, 1)
#define PANTILT_DISABLE  _IO(PANTILT_MAGIC, 2)
#define PANTILT_HOME     _IO(PANTILT_MAGIC, 3)
#define PANTILT_SET_POS  _IOW(PANTILT_MAGIC, 4, struct pantilt_pos)
#define PANTILT_GET_STATE  _IOR(PANTILT_MAGIC, 5, struct pantilt_state)
#define PANTILT_SET_SPEED  _IOW(PANTILT_MAGIC, 6, struct pantilt_speed)

#endif
