/* SPDX-License-Identifier: MIT */
#ifndef EVCOPY_H
#define EVCOPY_H

#include <libevdev/libevdev.h>

/* What makes the copy from the view it is given: 0, or a negative errno */
typedef int (*evcopy_create_fn)(const struct libevdev *view, void *data);

/* The copy's name: the touch screen's, and whose copy it is */
#define EVCOPY_NAME_SUFFIX " (mocha-touchkeys)"

/*
 * The copy of the touch screen: what it reports, under a name of its own,
 * with touchkeys' codes in place of KEY_HOME, made by create from
 * libevdev's view of the device. KEY_HOME is out of that view only while
 * create runs: libevdev drops the events of a code its view does not have,
 * and the touch screen's KEY_HOME has to reach touchkeys.
 */
int evcopy_make(struct libevdev *dev, evcopy_create_fn create, void *data);

#endif
