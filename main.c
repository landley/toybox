/* Toybox infrastructure.
 *
 * Copyright 2006 Rob Landley <rob@landley.net>
 */

#include "toys.h"

// Populate toy_list[].

#undef NEWTOY
#undef OLDTOY
#define NEWTOY(name, opts, flags) {#name, name##_main, OPTSTR_##name, flags},
#define OLDTOY(name, oldname, flags) \
  {#name, oldname##_main, OPTSTR_##oldname, flags},
// sticking "const" on this doesn't help because it's got function pointers
// in its initializer. In theory static binaries should still be able to put
// it in rodata, but neither gcc nor llvm is smart enough to do so, and
// neither static PIE nor fdpic would benefit.
struct toy_list toy_list[] = {
#include "generated/newtoys.h"
};

struct arphrd_list arphrd_list[] = {
#include "generated/arphrd.h"
{"generic",0} };

// global context for this command.

struct toy_context toys;
union global_union this;
char toybuf[4096], libbuf[4096];
const char *toybox_version = TOYBOX_VERSION;

struct toy_list *toy_find(char *name)
{
  int top, bottom, middle;

  if (!CFG_TOYBOX || strchr(name, '/')) return 0;

  // Multiplexer name works as prefix, else skip first entry (it's out of order)
  if (!toys.which && strstart(&name, toy_list->name)) return toy_list;
  bottom = 1;

  // Binary search to find this command.
  top = ARRAY_LEN(toy_list)-1;
  for (;;) {
    int result;

    middle = (top+bottom)/2;
    if (middle<bottom || middle>top) return 0;
    result = strcmp(name,toy_list[middle].name);
    if (!result) return toy_list+middle;
    if (result<0) top = --middle;
    else bottom = ++middle;
  }
}

// Figure out whether or not anything is using the option parsing logic,
// because the compiler can't figure out whether or not to optimize it away
// on its' own. NEED_OPTIONS becomes a constant allowing if() to optimize
// stuff out via dead code elimination.

#undef NEWTOY
#undef OLDTOY
#define NEWTOY(name, opts, flags) opts ||
#define OLDTOY(name, oldname, flags) OPTSTR_##oldname ||
static const int NEED_OPTIONS =
#include "generated/newtoys.h"
0;  // Ends the opts || opts || opts...

// Same trick but with the TRIMHELP plumbing.

#undef NEWTOY
#undef OLDTOY
#define NEWTOY(name, opts, flags) ((flags)&TOYFLAG_TRIMHELP) ||
#define OLDTOY(name, oldname, flags) ((flags)&TOYFLAG_TRIMHELP) ||
static const int NEED_TRIMHELP =
#include "generated/newtoys.h"
0;

// Populate help text array

#undef NEWTOY
#undef OLDTOY
#define NEWTOY(name,opt,flags) HELP_##name "\0"
#if CFG_TOYBOX
#define OLDTOY(name,oldname,flags) "\xff" #oldname "\0"
#else
#define OLDTOY(name, oldname, flags) HELP_##oldname "\0"
#endif

#if CFG_TOYBOX_ZHELP
#include "generated/zhelp.h"
static const char *help_data = 0;
#else
#include "generated/help.h"
static const char help_array[] =
#include "generated/newtoys.h"
;
static const char *help_data = help_array;
#define zhelp_data 0
#define ZHELP_LEN 0
#endif

void show_help(int flags)
{
  int i = toys.which-toy_list;
  char *s;

  if (!CFG_TOYBOX_HELP) return;

  if (CFG_TOYBOX_ZHELP)
    gunzip_mem(zhelp_data, sizeof(zhelp_data), help_data = xmalloc(ZHELP_LEN),
      ZHELP_LEN);

  if (flags&HELP_HEADER)
    printf("Toybox %s"USE_TOYBOX(" multicall binary")"%s\n\n",
      toybox_version, (CFG_TOYBOX && i) ? " (see toybox --help)"
      : " (see https://landley.net/toybox)");

  for (;;) {
    for (s = help_data; i--; s += strlen(s)+1);
    // If it's an alias, restart search for real name
    if (*s != 255) break;
    i = toy_find(++s)-toy_list;
    if ((flags & HELP_SEE) && toy_list[i].flags) {
      if (flags & HELP_HTML) printf("See <a href=#%s>%s</a>\n", s, s);
      else printf("%s see %s\n", toys.which->name, s);

      return;
    }
  }

  // Only "help -u" calls HELP_USAGE
  if (CFG_HELP && (flags&HELP_USAGE)) {
    strstart(&s, "usage: ");
    printf("%.*s\n", (int)strcspn(s, "\n"), s);
  } else if (!NEED_TRIMHELP || !(toys.which->flags&TOYFLAG_TRIMHELP)) puts(s);
  // TRIMHELP lines starting with ! are only displayed with BIGHELP,
  // and the starting ! is edited out either way.
  else {
    int big = toys.which->flags&TOYFLAG_BIGHELP, usage = 1;

    for (; *s; s++) {
      // For usage: line, chop out individual chars after each !
      if (usage && *s=='!') {
        s++;
        if (!big) continue;
      }
      putchar(*s);

      // For other lines, chop out whole lines starting with !
      if (*s=='\n') {
        usage = 0;
        if (s[1]=='!') {
          s++;
          if (big) continue;
          s += strcspn(s, "\n");
          if (!*s) return;
        }
      }
    }
    putchar('\n');
  }
}

static void unknown(char *name)
{
  toys.exitval = 127;
  toys.which = toy_list;
  help_exit("Unknown command %s", name);
}

// Parse --help and --version for (almost) all commands
void check_help(char **arg)
{
  long flags = toys.which->flags;

  if (!CFG_TOYBOX_HELP_DASHDASH || !*arg) return;
  if (!CFG_TOYBOX || toys.which!=toy_list) if (flags&TOYFLAG_NOHELP) return;

  if (!strcmp(*arg, "--help")) {
    if (CFG_TOYBOX && toys.which == toy_list && arg[1]) {
      toys.which = 0;
      if (!(toys.which = toy_find(arg[1]))) unknown(arg[1]);
    }
    show_help(HELP_HEADER);
    xexit();
  }

  if (!strcmp(*arg, "--version")) {
    // Lie to autoconf when it asks stupid questions, so configure regexes
    // that look for "GNU sed version %f" greater than some old buggy number
    // don't fail us for not matching their narrow expectations.
    if (flags&TOYFLAG_AUTOCONF)
      sprintf(toybuf, " (is not GNU %s 9.0)", toys.which->name);
    xprintf("toybox %s%s\n", toybox_version, toybuf);
    xexit();
  }
}

// Replace any --fuzz-arg arguments with lines from input.
char** fuzz_argv(char** argv) {
  // While fuzzing, block side effects to the system.
  struct rlimit limit = { .rlim_cur = 0, .rlim_max = 0 };
  setrlimit(RLIMIT_NOFILE, &limit); // No new files.
  setrlimit(RLIMIT_NPROC, &limit);  // No new processes.

  for (int i = 0; argv[i]; i++) {
    if (strcmp(argv[i], "--fuzz-arg") != 0) continue;

    // Read in stdin one byte at a time so that afterwards the toy
    // command can read the rest as input.
    char* buf = xzalloc(100);
    for (int j = 0; j < 99; j++) {
      if (read(0, buf+j, 1) < 1) {
        break;
      }
      if (buf[j] == '\n') {
        buf[j] = 0;
        break;
      }
    }
    argv[i] = buf;
  }
  return argv;
}

// Setup toybox global state for this command.
void toy_singleinit(struct toy_list *which, char *argv[])
{
  toys.which = which;
  toys.toycount = ARRAY_LEN(toy_list);

#ifdef FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION
  toys.argv = fuzz_argv(argv);
#else
  toys.argv = argv;
#endif

  if (NEED_OPTIONS && which->options) get_optflags();
  else {
    check_help(toys.optargs = argv+1);
    for (toys.optc = 0; toys.optargs[toys.optc]; toys.optc++);
  }

  // Setup we only want to do once: skip for multiplexer or NOFORK reentry
  if (!(CFG_TOYBOX && which == toy_list) && !(which->flags & TOYFLAG_NOFORK)) {
    char *buf = 0;
    int btype = _IOFBF;

    toys.old_umask = umask(0);
    if (!(which->flags & TOYFLAG_UMASK)) umask(toys.old_umask);

    // Try user's locale, but if that isn't UTF-8 merge in a UTF-8 locale's
    // character type data. (Fall back to en_US for MacOS.)
    setlocale(LC_CTYPE, "");
    if (strcmp("UTF-8", nl_langinfo(CODESET)))
      uselocale(newlocale(LC_CTYPE_MASK, "C.UTF-8", 0) ? :
        newlocale(LC_CTYPE_MASK, "en_US.UTF-8", 0));

    if (which->flags & TOYFLAG_LINEBUF) btype = _IOLBF;
    else if (which->flags & TOYFLAG_NOBUF) btype = _IONBF;
    else buf = xmalloc(4096);
    setvbuf(stdout, buf, btype, buf ? 4096 : 0);
  }
}

// Full init needed by multiplexer or reentrant calls, calls singleinit at end
void toy_init(struct toy_list *which, char *argv[])
{
  void *oldwhich = toys.which;

  if (oldwhich) {
    memset(toybuf, 0, sizeof(toybuf));
    memset(&toys, 0, offsetof(struct toy_context, rebound));
    memset(&this, 0, sizeof(this));
  }

  // Drop permissions for non-suid commands.
  if (CFG_TOYBOX_SUID) {
    uid_t uid = getuid(), euid = geteuid();

    if (!oldwhich) toys.which = toy_list; // for error messages
    if (!(which->flags & TOYFLAG_STAYROOT)) {
      if (uid != euid) {
        if (setuid(uid)) perror_exit("setuid %d->%d", euid, uid); // drop root
        euid = uid;
        toys.wasroot++;
      }
    } else if (CFG_TOYBOX_DEBUG && uid && which != toy_list)
      error_msg("Not installed suid root");

    if ((which->flags & TOYFLAG_NEEDROOT) && euid) {
      toys.which = which;
      check_help(argv+1);
      help_exit("Not root");
    }
  }

  // Continue to portion of init needed by standalone commands
  toy_singleinit(which, argv);
}

// Run an internal toybox command.
// Only returns if it can't run command internally, otherwise xexit() when done.
void toy_exec_which(struct toy_list *which, char *argv[])
{
  // Return if we can't find it (which includes no multiplexer case),
  if (!which || (which->flags&TOYFLAG_NOFORK)) return;

  // Return if stack depth getting noticeable (proxy for leaked heap, etc).

  // Compiler writers have decided subtracting char * is undefined behavior,
  // so convert to integers. (LP64 says sizeof(long)==sizeof(pointer).)
  // Signed typecast so stack growth direction is irrelevant: we're measuring
  // the distance between two pointers on the same stack, hence the labs().
  if (!CFG_TOYBOX_NORECURSE && toys.stacktop) {
    int i;

    if (labs((long)toys.stacktop-(long)&which)>24000) return;
    for (i = 0; i<NSIG; i++) signal(i, SIG_DFL);
  }

  // Return if we need to re-exec to acquire root via suid bit.
  if (toys.which && (which->flags&TOYFLAG_ROOTONLY) && toys.wasroot) return;

  // Run command
  toy_init(which, argv);
  if (toys.which) toys.which->toy_main();
  xexit();
}

// Lookup internal toybox command to run via argv[0]
void toy_exec(char *argv[])
{
  toy_exec_which(toy_find(*argv), argv);
}

// Multiplexer command, first argument is command to run, rest are args to that.
// If first argument starts with - output list of command install paths.
void toybox_main(void)
{
  char *toy_paths[] = {"usr/", "bin/", "sbin/", 0}, *s = toys.argv[1];
  int i, j, len = 0;
  unsigned width = 80;

  // fast path: try to exec immediately.
  // (Leave toys.which null to disable suid return logic.)
  // Try dereferencing symlinks until we hit a recognized name
  while (s) {
    char *ss = basename(s);
    struct toy_list *tl = toy_find(ss);

    if (tl==toy_list && s!=toys.argv[1]) unknown(ss);
    toy_exec_which(tl, toys.argv+1);
    s = (0<readlink(s, libbuf, sizeof(libbuf))) ? libbuf : 0;
  }

  // For early error reporting
  toys.which = toy_list;

  if (toys.argv[1] && strcmp(toys.argv[1], "--long")) unknown(toys.argv[1]);

  // Output list of commands.
  terminal_size(&width, 0);
  for (i = 1; i<ARRAY_LEN(toy_list); i++) {
    int fl = toy_list[i].flags;
    if (fl & TOYMASK_LOCATION) {
      if (toys.argv[1])
        for (j = 0; toy_paths[j]; j++)
          if (fl & (1<<j)) len += printf("%s", toy_paths[j]);
      len += printf("%s",toy_list[i].name);
      if (++len > width-15) len = 0;
      xputc(len ? ' ' : '\n');
    }
  }
  xputc('\n');
}

int main(int argc, char *argv[])
{
  // Nommu has special reentry path, !stacktop = "vfork/exec self happened"
  if (!CFG_TOYBOX_FORK && (0x80 & **argv)) **argv &= 0x7f;

  // Snapshot stack location so we can detect recursion depth later.
  else toys.stacktop = &argc;

  // This is a constant so dead code elimination will remove the unused branch
  if (CFG_TOYBOX) {
    // Call the multiplexer with argv[] as its arguments so it can toy_find()
    toys.argv = argv-1;
    toybox_main();
  } else {
    // single command built standalone with no multiplexer is first list entry
    toy_singleinit(toy_list, argv);
    toy_list->toy_main();
  }

  xexit();
}
