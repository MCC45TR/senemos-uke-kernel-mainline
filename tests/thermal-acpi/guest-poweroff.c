/* SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <string.h>
#include <sys/reboot.h>
#include <unistd.h>

int main(void)
{
	char command_line[4096];
	FILE *cmdline;

	if (getpid() != 1)
		return 1;
	cmdline = fopen("/proc/cmdline", "r");
	if (!cmdline)
		return 1;
	if (!fgets(command_line, sizeof(command_line), cmdline) ||
	    !strstr(command_line, " uke_thermal_fixture=1 ")) {
		fclose(cmdline);
		return 1;
	}
	fclose(cmdline);
	sync();
	return reboot(RB_POWER_OFF) == 0 ? 0 : 1;
}
