// SPDX-License-Identifier: MIT
#include "light-hidl.h"

bool light_hidl_write_set_light(GBinderLocalRequest *request,
				enum light_type type,
				const struct light_state *state)
{
	struct light_state *copy;
	GBinderWriter writer;

	gbinder_local_request_init_writer(request, &writer);
	/* the request's own, as long as it lives: a call may outlive state */
	copy = gbinder_writer_new0(&writer, struct light_state);
	if (!copy)
		return false;
	*copy = *state;
	gbinder_writer_append_int32(&writer, (guint32)type);
	gbinder_writer_append_buffer_object(&writer, copy, sizeof(*copy));
	return true;
}

/*
 * A HIDL reply starts with the call's exception code: EX_NONE, 0, for none,
 * then what the call returns. After an exception comes its message instead.
 */
static bool read_no_exception(GBinderRemoteReply *reply, GBinderReader *reader)
{
	gint32 exception;

	gbinder_remote_reply_init_reader(reply, reader);
	return gbinder_reader_read_int32(reader, &exception) && exception == 0;
}

int light_hidl_read_status(GBinderRemoteReply *reply)
{
	GBinderReader reader;
	gint32 status;

	if (!reply || !read_no_exception(reply, &reader) ||
	    !gbinder_reader_read_int32(&reader, &status) || status < 0)
		return -1;
	return status;
}

int light_hidl_read_supports(GBinderRemoteReply *reply, enum light_type type)
{
	GBinderReader reader;
	const gint32 *types;
	gsize count = 0, size = 0;
	gsize i;

	if (!reply || !read_no_exception(reply, &reader))
		return -1;
	/* An empty vec is read as one too, with no elements: NULL is none */
	types = gbinder_reader_read_hidl_vec(&reader, &count, &size);
	if (!types)
		return -1;
	if (count && size != sizeof(*types))
		return -1;
	for (i = 0; i < count; i++)
		if (types[i] == (gint32)type)
			return 1;
	return 0;
}
