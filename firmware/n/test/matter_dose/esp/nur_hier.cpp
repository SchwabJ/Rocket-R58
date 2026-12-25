// Alle Pakete bleiben auf diesem Rechner: gebunden wird nur an die Schleife, und jedes Ziel wird dorthin umgeleitet. So geht
// aus dem Prüfstand nichts ins Heimnetz, und die Firewall des Rechners hat nichts zu fragen
#include <dlfcn.h>
#include <netinet/in.h>
#include <sys/socket.h>

static void nur_hier(sockaddr_storage &a)
{
    if (a.ss_family == AF_INET6) {
        auto &s = reinterpret_cast<sockaddr_in6 &>(a);
        s.sin6_addr = in6addr_loopback;
        s.sin6_scope_id = 0;
    } else if (a.ss_family == AF_INET) {
        reinterpret_cast<sockaddr_in &>(a).sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    }
}

extern "C" int bind(int f, const sockaddr *a, socklen_t n)
{
    static auto echt = reinterpret_cast<decltype(&bind)>(dlsym(RTLD_NEXT, "bind"));
    sockaddr_storage s = {};
    if (n > sizeof s) return -1;
    __builtin_memcpy(&s, a, n);
    nur_hier(s);
    return echt(f, reinterpret_cast<sockaddr *>(&s), n);
}

extern "C" ssize_t sendmsg(int f, const msghdr *m, int o)
{
    static auto echt = reinterpret_cast<decltype(&sendmsg)>(dlsym(RTLD_NEXT, "sendmsg"));
    sockaddr_storage s = {};
    msghdr k = *m;
    if (m->msg_name && m->msg_namelen <= sizeof s) {
        __builtin_memcpy(&s, m->msg_name, m->msg_namelen);
        nur_hier(s);
        k.msg_name = &s;
        k.msg_control = nullptr;   // die Schnittstelle passt nicht mehr
        k.msg_controllen = 0;
    }
    return echt(f, &k, o);
}
