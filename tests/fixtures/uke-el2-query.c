/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

#define QCOM_SCM_SVC_INFO 6
#define QCOM_SCM_INFO_IS_CALL_AVAIL 1
#define QCOM_SCM_SVC_BOOT 1
#define QCOM_SCM_ARGS(n) (n)
#define ARM_SMCCC_OWNER_SIP 2
#define ARM_SMCCC_OWNER_SHIFT 24
#define SCM_SMC_FNID(s, c) (((s) << 8) | (c))
#define SCM_LEGACY_FNID(s, c) (((s) << 10) | (c))

typedef uint32_t u32;
struct device { void *data; };
struct attribute { unsigned int unused; };
struct device_attribute { struct attribute attr; };
struct attribute_group { struct attribute **attrs; };
struct qcom_scm_res { unsigned long long result[3]; };
struct qcom_scm_desc { u32 svc, cmd, owner, arginfo; uint64_t args[10]; };
enum qcom_scm_convention {
    SMC_CONVENTION_ARM_64, SMC_CONVENTION_ARM_32, SMC_CONVENTION_LEGACY,
    SMC_CONVENTION_UNKNOWN,
};

static enum qcom_scm_convention selected_convention;
static struct qcom_scm_res mock_response;
static int mock_error, calls, publications;
static bool is_uke, return_words;

#define read_sysreg(reg) 4UL
#define is_hyp_mode_available() false
#define DEVICE_ATTR_RO(name) struct device_attribute dev_attr_##name
#define dev_info(dev, ...) ((void)(dev))
#define dev_warn(dev, ...) ((void)(dev))
#define pr_err(...) ((void)0)

static int of_machine_is_compatible(const char *name)
{
    assert(strcmp(name, "xiaomi,uke") == 0);
    return is_uke;
}

static int devm_device_add_group(struct device *dev, const struct attribute_group *group)
{
    assert(dev && group->attrs[0]);
    ++publications;
    return 0;
}

static void *dev_get_drvdata(struct device *dev) { return dev->data; }
static enum qcom_scm_convention __get_convention(void) { return selected_convention; }

static int qcom_scm_call(struct device *dev, const struct qcom_scm_desc *desc,
                         struct qcom_scm_res *response)
{
    assert(dev && desc->svc == QCOM_SCM_SVC_INFO);
    assert(desc->cmd == QCOM_SCM_INFO_IS_CALL_AVAIL && desc->arginfo == 1);
    assert(desc->owner == ARM_SMCCC_OWNER_SIP);
    assert(desc->args[0] == (selected_convention == SMC_CONVENTION_LEGACY ?
           SCM_LEGACY_FNID(QCOM_SCM_SVC_BOOT, 0x21) : 0x02000121));
    for (unsigned int i = 1; i < 10; ++i) assert(desc->args[i] == 0);
    ++calls;
    if (return_words) *response = mock_response;
    return mock_error;
}

static ssize_t emit(char *buf, size_t pos, const char *format, va_list ap)
{
    assert(pos < 4096);
    return vsnprintf(buf + pos, 4096 - pos, format, ap);
}

static ssize_t sysfs_emit(char *buf, const char *format, ...)
{
    va_list ap;
    va_start(ap, format);
    ssize_t result = emit(buf, 0, format, ap);
    va_end(ap);
    return result;
}

static ssize_t sysfs_emit_at(char *buf, size_t pos, const char *format, ...)
{
    va_list ap;
    va_start(ap, format);
    ssize_t result = emit(buf, pos, format, ap);
    va_end(ap);
    return result;
}

/* This includes the extracted driver logic and the fixture's device state. */
#include "observation.inc"

static void check(enum qcom_scm_convention convention, int error,
                  bool have_words, bool advertised, const char *expected)
{
    struct device dev = {0};
    struct qcom_scm scm = {.dev = &dev};
    char text[4096];
    dev.data = &scm;
    is_uke = true;
    selected_convention = convention;
    mock_error = error;
    return_words = have_words;
    mock_response = (struct qcom_scm_res){.result = {advertised, 2, 3}};
    calls = publications = 0;
    uke_el2_query_run(&scm);
    assert(calls == (convention != SMC_CONVENTION_UNKNOWN) && publications == 1);
    ssize_t length = uke_el2_query_show(&dev, NULL, text);
    assert(length == (ssize_t)strlen(text));
    assert(strstr(text, "mode=query-only\nphase=qcom-scm-probe\n"));
    assert(strstr(text, "exit_requested=0\n") && strstr(text, expected));
    assert(uke_el2_query_show(&dev, NULL, text) > 0);
    assert(calls == (convention != SMC_CONVENTION_UNKNOWN));
}

int main(void)
{
    struct device foreign = {0};
    struct qcom_scm scm = {.dev = &foreign};
    uke_el2_query_run(&scm);
    assert(!calls && !publications);
    check(SMC_CONVENTION_ARM_64, 0, true, true, "availability=advertised\n");
    check(SMC_CONVENTION_ARM_32, 0, true, false, "availability=not-advertised\n");
    check(SMC_CONVENTION_LEGACY, 0, true, true, "result0=0x1\nresult1=0x2\nresult2=0x3\n");
    check(SMC_CONVENTION_ARM_64, -EIO, false, false, "result0=null\nresult1=null\nresult2=null\n");
    check(SMC_CONVENTION_ARM_64, -EIO, true, true, "availability=unknown\n");
    check(SMC_CONVENTION_UNKNOWN, 0, false, false, "availability=unknown\n");
    puts("Uke SCM INFO fixtures passed");
}
