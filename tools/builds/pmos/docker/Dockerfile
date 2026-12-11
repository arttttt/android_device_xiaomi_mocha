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
ARG UID=1000
ARG GID=1000
RUN addgroup -g "$GID" pmos \
	&& adduser -D -u "$UID" -G pmos pmos \
	&& echo 'pmos ALL=(ALL) NOPASSWD: ALL' > /etc/sudoers.d/pmos

USER pmos
