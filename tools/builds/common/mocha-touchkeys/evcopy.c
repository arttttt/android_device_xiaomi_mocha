// SPDX-License-Identifier: MIT
#include <stdio.h>

#include "evcopy.h"
#include "touchkeys.h"

int evcopy_make(struct libevdev *dev, evcopy_create_fn create, void *data)
{
	char name[256];
	unsigned int i;
	int rc;

	snprintf(name, sizeof(name), "%s" EVCOPY_NAME_SUFFIX,
		 libevdev_get_name(dev));
	libevdev_set_name(dev, name);
	libevdev_disable_event_code(dev, EV_KEY, KEY_HOME);
	for (i = 0; i < touchkeys_n_added_codes; i++)
		libevdev_enable_event_code(dev, EV_KEY, touchkeys_added_codes[i],
					   NULL);

	rc = create(dev, data);

	libevdev_enable_event_code(dev, EV_KEY, KEY_HOME, NULL);
	return rc;
}
