/* RunAtLoad job. One bootstrap_look_up forces launchd to spawn Sightglass. */
typedef unsigned int n31_port;
extern n31_port bootstrap_port;
extern int bootstrap_look_up(n31_port bp, const char *name, n31_port *out);
extern int open(const char *path, int flags, ...);
extern long write(int fd, const void *buf, unsigned long n);
extern int close(int fd);
extern unsigned sleep(unsigned seconds);

int main(void)
{
    n31_port port = 0;
    int kr;
    char msg[48];
    int i;
    unsigned v;
    int fd;

    kr = bootstrap_look_up(bootstrap_port, "com.apple.osdiags.Sightglass", &port);
    msg[0] = 'k'; msg[1] = 'r'; msg[2] = '=';
    i = 3;
    if (kr < 0) {
        msg[i++] = '-';
        v = (unsigned)(-kr);
    } else {
        v = (unsigned)kr;
    }
    {
        char tmp[16];
        int n = 0;
        if (v == 0)
            tmp[n++] = '0';
        while (v) {
            tmp[n++] = (char)('0' + (v % 10));
            v /= 10;
        }
        while (n)
            msg[i++] = tmp[--n];
    }
    msg[i++] = ' ';
    msg[i++] = 'p';
    msg[i++] = '=';
    v = port;
    {
        char tmp[16];
        int n = 0;
        if (v == 0)
            tmp[n++] = '0';
        while (v) {
            tmp[n++] = (char)('0' + (v % 10));
            v /= 10;
        }
        while (n)
            msg[i++] = tmp[--n];
    }
    msg[i++] = '\n';
    fd = open("/private/var/logs/sgkick.txt", 0x209, 0644);
    if (fd >= 0) {
        write(fd, msg, (unsigned long)i);
        close(fd);
    }
    write(2, msg, (unsigned long)i);
    for (;;)
        sleep(30);
    return 0;
}
