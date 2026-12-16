/* count.c - Progress indicator from stdin to stdout
 *
 * Copyright 2002 Rob Landley <rob@landley.net>

USE_COUNT(NEWTOY(count, "ls", TOYFLAG_USR|TOYFLAG_BIN))

config COUNT
  bool "count"
  default y
  help
    usage: count [-ls] [FILE...]

    Like cat with a progress indicator written to stderr.

    -l	Long output (total bytes, human readable, transfer rate, elapsed time)
    -s	Skip past bad input data, outputting zeroes.
*/

#define FOR_count
#include "toys.h"

GLOBALS(
  unsigned long long size, start;
  unsigned tick, *slice;
)

static void display(unsigned long long now)
{
  unsigned long long bb;
  unsigned seconds, ii, len = TT.tick ? minof(TT.tick, 63): 1;

  // bytes, human readable size, elapsed time, rate over last 16 seconds
  if (FLAG(l)) {
    human_readable(toybuf+256, TT.size, 0);
    seconds = (now - TT.start)/1000;

    // We zero new period and count it immediately, which lowers the average
    // if we haven't had time to fill it yet. Compensate by keeping one extra
    // old period and adding prorated fraction of it.
    bb = (TT.slice[63&(TT.tick-len)]*(250-(now%250)))/250;

    // Add up periods, convert to seconds via elapsed milliseconds
    for (ii = 0; ii<len;) bb += TT.slice[63&(TT.tick-ii++)];
    len *= 250;
    if (now>TT.start && len>now-TT.start) len = now-TT.start;
    human_readable(toybuf+512, (bb*1000)/len, 0);

    sprintf(toybuf+1024, ", %sb, %sb/s, %um%02us", toybuf+256, toybuf+512,
      seconds/60, seconds%60);
  }
  dprintf(2, "%llu bytes%s   \r", TT.size, toybuf+1024);
}

void do_count(int fd, char *name)
{
  struct pollfd pfd = {fd, POLLIN, 0};
  struct stat st1, st2;
  unsigned long long now, then;
  int len, span = 512<<(FLAG(s)*7);
  char *buf = xmalloc(span);

  TT.slice = (void *)toybuf;
  TT.start = now = then = millitime();

  // If stdout and stderr go to the same place, only emit summary line at end
  if (!fstat(1, &st1) && !fstat(2, &st2) && same_file(&st1, &st2))
    then = now+INT_MAX;

  // poll, print if data not ready, update 4x/second otherwise
  for (;;) {
    // Update display 4x/second
    if ((now = millitime())>=then) {
      display(now);
      while (then<=now) {
        then += 250;
        if (FLAG(l)) TT.slice[63&++TT.tick] = 0;
      }
    }
    if (!(len = poll(&pfd, 1, then-now))) continue;
    if (len<0 && errno != EINTR && errno != ENOMEM) perror_exit(0);
    if ((len = read(fd, buf, span))) {
      if (len<0) {
        dprintf(2, "\n");
        (FLAG(s) ? perror_msg : perror_exit)("read@%lld", TT.size);
        lseek(fd, TT.size += span, SEEK_SET);
        memset(buf, 0, span);
      }
      if (len != writeall(1, buf, len)) {
        dprintf(2, "\n");
        perror_exit("write%lld", TT.size);
      }
      TT.size += len;
      TT.slice[63&TT.tick] += len;
      if ((now = millitime())-then<250) continue;
    }
    if (!len) break;
  }
  display(now);
  dprintf(2, "\n");
}

void count_main(void)
{
  loopfiles(toys.optargs, do_count);
}
