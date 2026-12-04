/* SPDX-License-Identifier: GPL-2.0-only */
#include <errno.h>
#include <inttypes.h>
#include <linux/genetlink.h>
#include <linux/thermal.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static unsigned int number(const char *text)
{
	char *end;
	unsigned long value;

	errno = 0;
	value = strtoul(text, &end, 0);
	if (errno || end == text || *end || value > UINT_MAX)
		exit(2);
	return (unsigned int)value;
}

static int matching_trip(struct nlmsghdr *header, unsigned int zone,
			 unsigned int trip, uint32_t *temperature)
{
	const struct genlmsghdr *event = NLMSG_DATA(header);
	size_t remain = NLMSG_PAYLOAD(header, GENL_HDRLEN);
	const unsigned char *next = (const unsigned char *)event + GENL_HDRLEN;
	uint32_t event_zone = UINT32_MAX, event_trip = UINT32_MAX;

	if (event->cmd != THERMAL_GENL_EVENT_TZ_TRIP_UP)
		return 0;
	*temperature = UINT32_MAX;
	while (remain >= sizeof(struct nlattr)) {
		const struct nlattr *attr = (const struct nlattr *)next;
		size_t padded = NLA_ALIGN(attr->nla_len);
		uint32_t value;

		if (attr->nla_len < NLA_HDRLEN || padded > remain)
			return 0;
		if (attr->nla_len == NLA_HDRLEN + sizeof(value)) {
			memcpy(&value, next + NLA_HDRLEN, sizeof(value));
			switch (attr->nla_type & NLA_TYPE_MASK) {
			case THERMAL_GENL_ATTR_TZ_ID:
				event_zone = value;
				break;
			case THERMAL_GENL_ATTR_TZ_TRIP_ID:
				event_trip = value;
				break;
			case THERMAL_GENL_ATTR_TZ_TEMP:
				*temperature = value;
				break;
			}
		}
		remain -= padded;
		next += padded;
	}
	return event_zone == zone && event_trip == trip &&
	       *temperature != UINT32_MAX;
}

int main(int argc, char **argv)
{
	struct sockaddr_nl local = { .nl_family = AF_NETLINK }, peer;
	struct timeval timeout = { .tv_sec = 18 };
	unsigned int family, group, zone, trip;
	int socket_fd;
	union {
		struct nlmsghdr aligned;
		unsigned char bytes[4096];
	} buffer;

	if (argc != 5)
		return 2;
	family = number(argv[1]);
	group = number(argv[2]);
	zone = number(argv[3]);
	trip = number(argv[4]);
	socket_fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_GENERIC);
	if (socket_fd < 0 ||
	    bind(socket_fd, (struct sockaddr *)&local, sizeof(local)) < 0 ||
	    setsockopt(socket_fd, SOL_NETLINK, NETLINK_ADD_MEMBERSHIP, &group, sizeof(group)) < 0 ||
	    setsockopt(socket_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0) {
		perror("thermal event subscription");
		return 1;
	}
	puts("THERMAL_LAB_PASSIVE_LISTENING");
	fflush(stdout);

	for (;;) {
		socklen_t peer_size = sizeof(peer);
		ssize_t length;
		int remain;
		struct nlmsghdr *message;

		length = recvfrom(socket_fd, buffer.bytes, sizeof(buffer.bytes),
				  MSG_TRUNC, (struct sockaddr *)&peer, &peer_size);
		if (length < 0) {
			perror("thermal event read");
			return 1;
		}
		if ((size_t)length > sizeof(buffer.bytes) || peer_size != sizeof(peer) ||
		    peer.nl_family != AF_NETLINK || peer.nl_pid != 0)
			continue;
		remain = (int)length;
		message = &buffer.aligned;
		for (; NLMSG_OK(message, remain); message = NLMSG_NEXT(message, remain)) {
			uint32_t temperature;
			struct timespec stamp;

			if (message->nlmsg_type != family ||
			    message->nlmsg_len < NLMSG_LENGTH(GENL_HDRLEN) ||
			    !matching_trip(message, zone, trip, &temperature))
				continue;
			if (clock_gettime(CLOCK_MONOTONIC, &stamp) < 0)
				return 1;
			printf("THERMAL_LAB_PASSIVE_UP time=%ld.%09ld temperature=%" PRIu32 "\n",
			       (long)stamp.tv_sec, stamp.tv_nsec, temperature);
			close(socket_fd);
			return 0;
		}
	}
}
