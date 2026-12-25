// SPDX-License-Identifier: GPL-2.0-only
/* PID 1 for an isolated ARM64 test disk, with no host network. */
#include <linux/rtnetlink.h>
#include <linux/xfrm.h>
#include <asm/unistd.h>
#include <linux/reboot.h>

static long call(long n,long a,long b,long c,long d,long e,long f)
{
    register long x8 asm("x8")=n,x0 asm("x0")=a,x1 asm("x1")=b,x2 asm("x2")=c;
    register long x3 asm("x3")=d,x4 asm("x4")=e,x5 asm("x5")=f;
    asm volatile("svc 0":"+r"(x0):"r"(x8),"r"(x1),"r"(x2),"r"(x3),"r"(x4),"r"(x5):"memory","cc");
    return x0;
}
#define check(expr) do { if (!(expr)) { print("FAIL " #expr "\n"); goto done; } } while (0)
static void print(const char *s)
{
    int n=0;
    while (s[n]) ++n;
    call(__NR_write,1,(long)s,n,0,0,0);
}
static int transact(int protocol,struct nlmsghdr *req,int type)
{
    static struct sockaddr_nl addr={.nl_family=16};
    static union { struct nlmsghdr h; char buf[4096]; } reply;
    int fd=call(__NR_socket,16,3,protocol,0,0,0);
    if(fd<0) return 0;
    int n=call(__NR_sendto,fd,(long)req,req->nlmsg_len,0,(long)&addr,sizeof(addr));
    if(n!=(int)req->nlmsg_len) return 0;
    n=call(__NR_recvfrom,fd,(long)&reply,sizeof(reply),0,0,0);
    call(__NR_close,fd,0,0,0,0,0);
    if(n<20 || reply.h.nlmsg_type!=type || reply.h.nlmsg_seq!=req->nlmsg_seq) return 0;
    return type!=NLMSG_ERROR || ((struct nlmsgerr *)NLMSG_DATA(&reply.h))->error==0;
}
static int contains(const char *file,const char *key)
{
    static char buf[4096];
    int fd=call(__NR_openat,-100,(long)file,0,0,0,0);
    if(fd<0) return 0;
    int n=call(__NR_read,fd,(long)buf,sizeof(buf),0,0,0);
    call(__NR_close,fd,0,0,0,0,0);
    for(int i=0;i<n;i++) {
        int j=0;
        while(i+j<n && key[j] && buf[i+j]==key[j]) j++;
        if(!key[j]) return 1;
    }
    return 0;
}
void _start(void)
{
    static struct { struct nlmsghdr h; unsigned int info; } query={
        {sizeof(query),XFRM_MSG_GETSPDINFO,NLM_F_REQUEST,1,0},0};
    static struct {
        struct nlmsghdr h; struct ifinfomsg info;
        struct rtattr name; char ifname[8];
        struct rtattr link,kind; char mode[8];
        struct rtattr data,id; unsigned int if_id;
    } link={
        .h={sizeof(link),RTM_NEWLINK,NLM_F_REQUEST|NLM_F_ACK|NLM_F_CREATE|NLM_F_EXCL,2,0},
        .name={9,IFLA_IFNAME},.ifname="ip77",
        .link={28,IFLA_LINKINFO},.kind={9,IFLA_INFO_KIND},.mode="xfrm",
        .data={12,IFLA_INFO_DATA},.id={8,IFLA_XFRM_IF_ID},.if_id=77};
    check(call(__NR_mount,(long)"proc",(long)"/proc",(long)"proc",0,0,0)==0);
    check(transact(NETLINK_XFRM,&query.h,XFRM_MSG_NEWSPDINFO));
    check(transact(NETLINK_ROUTE,&link.h,NLMSG_ERROR));
    check(contains("/proc/net/dev","ip77:"));
    check(contains("/proc/net/xfrm_stat","XfrmInError"));
    check(contains("/proc/net/ip_tables_targets","NFLOG\n"));
    check(contains("/proc/net/ip_tables_matches","u32\n"));
    check(contains("/proc/net/ip6_tables_targets","NFLOG\n"));
    check(contains("/proc/net/ip6_tables_matches","u32\n"));
    long fd=call(__NR_openat,-100,(long)"/af_key.ko",0,0,0,0);
    check(fd>=0 && call(__NR_finit_module,fd,(long)"",0,0,0,0)==0);
    check(call(__NR_socket,15,3,2,0,0,0)>=0);
    print("PASS XFRM SPD, xfrm link, counters, IPv4/6 NFLOG and u32, signed PF_KEY\n");
done:
    call(__NR_reboot,LINUX_REBOOT_MAGIC1,LINUX_REBOOT_MAGIC2,LINUX_REBOOT_CMD_POWER_OFF,0,0,0);
    for(;;) {}
}
