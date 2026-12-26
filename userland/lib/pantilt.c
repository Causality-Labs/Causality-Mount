#include <errno.h>
#include <stddef.h>

#include "pantilt.h"

struct pantilt
{
	int fd;
};

pantilt_t *pantilt_open(const char *path)
{
	(void)path;

	/* TODO: open the device and allocate the handle */
	errno = ENOSYS;
	return NULL;
}

void pantilt_close(pantilt_t *pt)
{
	(void)pt;

	/* TODO: close the device and free the handle */
}

int pantilt_enable(pantilt_t *pt)
{
	(void)pt;

	/* TODO: PANTILT_ENABLE */
	errno = ENOSYS;
	return -1;
}

int pantilt_disable(pantilt_t *pt)
{
	(void)pt;

	/* TODO: PANTILT_DISABLE */
	errno = ENOSYS;
	return -1;
}

int pantilt_home(pantilt_t *pt)
{
	(void)pt;

	/* TODO: PANTILT_HOME */
	errno = ENOSYS;
	return -1;
}

int pantilt_set_position(pantilt_t *pt, int32_t pan, int32_t tilt)
{
	(void)pt;
	(void)pan;
	(void)tilt;

	/* TODO: PANTILT_SET_POS */
	errno = ENOSYS;
	return -1;
}

int pantilt_get_position(pantilt_t *pt, int32_t *pan, int32_t *tilt)
{
	(void)pt;
	(void)pan;
	(void)tilt;

	/* TODO: PANTILT_GET_STATE */
	errno = ENOSYS;
	return -1;
}
