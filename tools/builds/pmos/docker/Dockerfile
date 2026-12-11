# pmbootstrap and what it runs on the host side. pmbootstrap itself is not
# in the image: ../build.sh mounts the pinned checkout from the tree, so the
# image never has to change when the pin moves.
FROM alpine:3.22

RUN apk add --no-cache \
	coreutils \
	git \
	losetup \
	multipath-tools \
	openssl \
	procps-ng \
	python3 \
	sudo \
	tar

# pmbootstrap refuses to run as root and calls sudo for what needs it. The
# user has the host user's ids, so what it writes into the mounted work
# directory belongs to that user on the host.
# A host group whose id Alpine already uses (100 is "users") is joined
# rather than created again, which addgroup would refuse.
ARG UID=1000
ARG GID=1000
RUN group="$(awk -F: -v gid="$GID" '$3 == gid { print $1; exit }' /etc/group)" \
	&& if [ -z "$group" ]; then addgroup -g "$GID" pmos && group=pmos; fi \
	&& adduser -D -u "$UID" -G "$group" pmos \
	&& echo 'pmos ALL=(ALL) NOPASSWD: ALL' > /etc/sudoers.d/pmos

USER pmos
