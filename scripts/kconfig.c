#include <ctype.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/*
mainmenu, source, comment
config
  bool "string"
  int "string"
  range 123 456
  default y/n/SYMBOL
  depends [on] SYMBOL
  help
menu/choice
  prompt "string"
  default, help
  [config...]
endmenu/endchoice

# bool without a string is invisible, no prompt just help text
*/

// Data we're collecting about each entry
struct kconfig {
  struct kconfig *next, *contain;
  char *symbol, *value, *type, *prompt, *def, *depend, *help, *min, *max;
};

// 0 = allnoconfig, 1 = defconfig, 2 = allyesconfig, 4 = randconfig
int cfgtype;

__attribute__((format(printf, 1, 2))) _Noreturn void error_exit(char *msg, ...)
{
  va_list va;

  va_start(va, msg);
  fprintf(stderr, "kconf: ");
  vfprintf(stderr, msg, va);
  va_end(va);

  exit(1);
}

char *xstrndup(char *s, unsigned len)
{
  if (!(s = strndup(s, len))) error_exit("alloc %u\n", len);

  return s;
}

char *xstrdup(char *s)
{
  return xstrndup(s, strlen(s));
}

// Skip/remove leading space, quotes, and escapes within quotes
char *trim(char *s)
{
  int len, in, out;

  while (isspace(*s)) s++;
  len = strlen(s);
  if (*s=='\"' && s[len-1]=='\"') {
    s[--len]=0;
    s++;
    for (in = out = 0; in<len; in++) {
      if (s[in]=='\\') in++;
      s[out++] = s[in];
    }
    s[out] = 0;
  }

  return s;
}

// Get trimmed line
char *getrimline(FILE *fp)
{
  char *line = 0, *s;
  size_t size;

  if (1>getline(&line, &size, fp)) return 0;

  // Trim trailing whitespace
  for (s = line+strlen(line); --s>=line;) {
    if (!isspace(*s)) break;
    *s = 0;
  }

  return line;
}

// Check string against 0 terminated array of strings, return 0 if no match
int strany(char *needle, char *haystack[])
{
  int ii;

  for (ii = 0; haystack[ii] && strcmp(needle, haystack[ii]); ii++);

  return haystack[ii] ? ii+1 : 0;
}

// Free *to, assign *to = *from, and zero *from.
void bump(char **to, char **from)
{
  free(*to);
  *to = *from;
  *from = 0;
}

// Read Config.in file, recursing into "source" lines
struct kconfig *read_Config(char *name, struct kconfig *contain)
{
  FILE *fp = fopen(name, "r");
  char *line, *help = 0, *s, *ss;
  struct kconfig *kc = 0, *klist = 0, *wascontain = contain;
  int ii, jj, count = 1, hindent;
  size_t size;

  if (!fp) error_exit("Can't open '%s'\n", name);
  for (; (s = line = getrimline(fp)); free(line), count++) {
    // Append help text?
    if (help) {
      if (!kc) { fp = 0; break; }
      for (ii = 0; *s==' ' || *s=='\t'; s++) {
        if (*s=='\t') ii |= 7;
        ii++;
        if (*help && hindent<ii) break;
      }
      if (!*help) {
        if (!*s) continue;
        hindent = ii;
      }

      // Does this end the help block?
      jj = strlen(help);
      if (ii<hindent && *s) {
        for (ii = strlen(help); ii--; help[ii]=0) if (!isspace(help[ii])) break;
        kc->help = help;
        help = 0;
      } else {
        help = realloc(help, jj+strlen(s)+2);
        if (jj) help[jj++]='\n';
        strcpy(help+jj, s);

        continue;
      }
    }

    // What's the keyword?
    while (isspace(*s)) s++;
    if (!*s || *s=='#') continue;
    ss = s;
    while (*s && !isspace(*s)) s++;
    ss = xstrndup(ss, s-ss);

    // start a new config entry?
    if ((ii = strany(ss, (char *[]){"mainmenu", "menu", "choice", "comment",
      "config", "endmenu", "endchoice", 0}+!!contain)))
    {
      struct kconfig *kt = calloc(sizeof(struct kconfig), 1);

      if (--ii && !contain) { dprintf(2, "need mainmenu\n"); fp = 0; break; }
      if (ii>=4) {
        if (strcmp(ss+3+!contain->contain, contain->type)) { fp = 0; break; };
        contain = contain->contain;
      }
      kt->contain = contain;
      if (ii<=1) contain = kt;
      if (klist) kc = (kc->next = kt);
      else klist = kc = kt;
      if (ii==3) {
        if (!*s) { fp = 0; break; }
        kt->symbol = xstrdup(trim(s));
      } else if (*s) kt->prompt = xstrdup(trim(s));
      bump(&kt->type, &ss);
    } else if (!kc) { fp = 0; break; }
    // Include other file
    else if (!strcmp(ss, "source")) {
      struct kconfig *kt;

      if (!(kt = read_Config(trim(s), contain))) { fp = 0; break; }
      if (klist) kc = (kc->next = kt);
      else klist = kc = kt;
      while (kc->next) kc = kc->next;
    // start help block
    } else if (!strcmp(ss, "help")) help = xstrdup("");
    else if (!strcmp(ss, "range")) {
      if (!kc->type || strcmp(kc->type, "int") || 2!=sscanf(s, "%*s %*s")) {
        fp = 0;
        break;
      }
    } else if (!strcmp(ss, "default")) kc->def = xstrdup(trim(s));
    else if (strany(ss, (char *[]){"bool", "int", "string", "prompt", 0})) {
      if (*ss!='p') bump(&kc->type, &ss);
      ss = xstrdup(trim(s));
      bump(&kc->prompt, &ss);
    } else if (!strcmp(ss, "depends")) {
      while (isspace(*s)) s++;
      if (s[0]=='o' && s[1]=='n' && isspace(s[2])) s += 3;
      ss = xstrdup(trim(s));
      bump(&kc->depend, &ss);
    } else { fp = 0; break; }

    free(ss);
  }

  if (!fp) error_exit("%s[%d]: bad %s\n", name, count, line ? : "");
  fclose(fp);
  if (wascontain ? contain!=wascontain : !!contain->contain)
    error_exit("%s unbalanced", name);

  return klist;
}

// TODO: randconfig isn't randomizing CHOICE entries
// Return current value of symbol, whether set or default, ignoring dependencies
int value(struct kconfig *kc)
{
  char *s = kc->value ? : kc->def ? : 0;

  if (!s) {
    if (!strcmp(kc->contain->type, "choice"))
      return !strcmp(kc->contain->def, kc->symbol);
    s = "";
  }
  if (*kc->type!='b') return atoi(s);
  if (kc->value) return *kc->value=='y';
  if (cfgtype==1 || !*kc->prompt) return *s=='y';
  if (cfgtype==3) return random()&1;
  return !!cfgtype;
}

// Find symbol by name
struct kconfig *lookup(struct kconfig *klist, char *symbol)
{
  for (;klist; klist = klist->next)
    if (klist->symbol && !strcmp(klist->symbol, symbol)) break;

  return klist;
}

// TODO: parentheses, select
// Return value of symbol as masked by dependencies
int depends(struct kconfig *klist, struct kconfig *kc)
{
  struct kconfig *kt;
  char *ss, *tt, *sym;
  int rc = 1, flip;

  if (kc->depend) for (ss = kc->depend; *ss;) {
    for (tt = ss; *tt && !isspace(*tt);) tt++;
    if (tt==ss) break;
    ss = sym = xstrndup(ss, tt-ss);
    sym += flip = *sym=='!';
    while (isspace(*tt)) tt++;
    if (!strcmp("&&", sym)) {
      if (!rc) return 0;
    } else if (!strcmp("||", sym)) {
      if (rc) return 1;
    } else if (!(kt = lookup(klist, sym)))
      error_exit("unknown dependency %s in %s\n", sym, kc->symbol);
    else {
      rc = depends(klist, kt) ? value(kt) : 0;
      if (flip) rc = !rc;
    }
    free(ss);
    ss = tt;
  }

  return rc;
}

void set_val(struct kconfig *kk, char *val)
{
  struct kconfig *k2;

  if (!strcmp(kk->contain->type, "choice")) {
    for (k2 = kk; k2->contain == kk->contain; k2 = k2->next) {
      free(k2->value);
      k2->value = 0;
    }
    free(kk->contain->def);
    kk->contain->def = xstrdup(kk->symbol);
  }
  val = xstrdup(val);
  bump(&kk->value, &val);
}

// Set values for symbols
void read_dotconfig(struct kconfig *klist, FILE *fp)
{
  char *line, *s, *name, *val;
  struct kconfig *kk;

  for (; (line = getrimline(fp)); free(line)) {
    // kconfig has a crazy way to say SYMBOL=n
    if (!strncmp(line, "# CONFIG_", 9) && (s = strchr(line+9, ' '))
      && !strcmp(s, " is not set"))
    {
      *s = 0;
      name = line+9;
      val = "n";
    } else if (!strncmp(line, "CONFIG_", 7) && (s = strchr(line, '='))) {
      *s = 0;
      name=line+7;
      val = s+1;
    } else {
      for (s = line; isspace(*s); s++);
      if (*s && *s!='#') error_exit("bad line %s\n", line);
      continue;
    }
    if (!(kk = lookup(klist, name))) error_exit("bad symbol %s\n", name);
    else set_val(kk, val);
  }

  fclose(fp);
}

// Read Config.in (and maybe other files), set symbols, write .config
int main(int argc, char *argv[])
{
  struct kconfig *kc = read_Config("Config.in", 0), *kk, *kt;
  char *ss = argv[1], *rr = "ndyrhmco", *tt, *esc = "\n\\\"", buf[64];
  struct scene { struct scene *next; char *seen; } *seen = 0, *sen;
  time_t t = time(0);
  unsigned type;
  FILE *fp;
  int ii, min, max;

  if (argc!=2 || *ss!='-' || (!ss[1] || !(tt = strchr(rr, ss[1]))||ss[2]))
    error_exit("Need -[%s]\n", rr);
  cfgtype = tt-rr;
  if (cfgtype>3) cfgtype = 1; // interactive config falls back to defconfig

  // Emit help.h instead of .config
  if (*tt=='h') {
    for (kk = kc; kk; kk = kk->next) {
      if (!kk->symbol || !kk->help) continue;
      printf("#define HELP_");
      for (ss = kk->symbol; *ss; ss++) putchar(tolower(*ss));
      printf(" \"");
      for (ss = kk->help; *ss; ss++)
        if (!(tt = strchr(esc, *ss))) putchar(*ss);
        else printf("\\%c", "n\\\""[tt-esc]);
      printf("\"\n\n");
    }

    return 0;
  }

  if ((ss = getenv("KCONFIG_ALLCONFIG")) && *ss) {
    if (!(fp = fopen(ss, "r"))) error_exit("bad KCONFIG_ALLCONFIG=%s\n", ss);
    read_dotconfig(kc, fp);
  }

  if (strchr("mco", *tt))
    if ((fp = fopen(getenv("KCONFIG_CONFIG") ? : ".config", "r")))
      read_dotconfig(kc, fp);

  // menuconfig
  if (*tt=='m') printf("TODO: -m\n");

  // TODO oldconfig
  // old style interactive config
  else if (*tt=='c' || *tt=='o') for (rr = 0, kk = kc; kk; kk = kt) {
    kt = kk->next;
    if (!kk->prompt || !*kk->prompt) continue;

    // Determine indentation level
    while (seen && (!kk->depend || (strncmp(kk->depend, seen->seen,
      ii = strcspn(kk->depend, " ")) || seen->seen[ii])))
    {
      rr = (void *)seen;
      seen = seen->next;
      free(rr);
    }
    if (!depends(kc, kk)) continue;
    if (*tt=='o') {
      if (!strcmp(kk->type, "choice")) {
        for (ii = 0; !strcmp(kt->type, "bool"); kt = kt->next) ii += !kt->value;
        if (!ii) continue;
        kt = kk->next;
      } else if (kk->value) continue;
    }
    if (kk->symbol) {
      rr = (void *)seen;
      if (!(seen = malloc(sizeof(*seen)))) error_exit("malloc");
      seen->next = (void *)rr;
      seen->seen = kk->symbol;
    }

    // Display prompt
    if ((ii = strany(kk->type, (char *[]){"comment", "menu", 0}))) {
      if (*tt!='o')
        dprintf(2, (char *[]){"%s\n", "*\n%s\n*\n", 0}[ii-1], kk->prompt);
      continue;
    }
    if (!strcmp(kk->type, "choice")) {
      dprintf(2, "%s\n", kk->prompt ? : "ERROR");
      if (!kk->def && !(kk->def = kk->next->symbol)) error_exit("tilt");
      for (ii = 0; !strcmp(kt->type, "bool"); kt = kt->next)
        dprintf(2, "%c %d. %s\n", " >"[!strcmp(kk->def, kt->symbol)], ++ii,
          kt->prompt);
      min = 1;
      dprintf(2, "Choice [1-%d?]: ", max = ii);
    } else {
      if (!strcmp(kk->type, "bool"))
        sprintf(rr = buf, "%s/?", value(kk) ? "Y/n" : "N/y");
      else if (!strcmp(kk->type, "int")) {
        if (kk->min)
          sprintf(buf, "%d-%d:", min = atoi(kk->min), max = atoi(kk->max));
        else min = 0, max = INT_MAX, *buf = 0;
        ii = min;
        if (kk->def) ii = atoi(kk->def);
        sprintf((rr = buf)+strlen(buf), "%d", ii);
      } else if (!strcmp(kk->type, "string")) rr = kk->def ? : "";
      else continue;
      for (ii = 0, sen = seen; sen; sen = sen->next) ii++;
      dprintf(2, "% *s%s (%s) [%s] ", 2*(ii-1), "", kk->prompt, kk->symbol, rr);
    }

    // Read input
    if (!(rr = getrimline(stdin))) error_exit("abort");
    if (!*rr) {
      free(rr);
      continue;
    }
    if (*rr=='?') {
      dprintf(2, "%s\n", kk->help);
      kt = kk;
    } else if (strchr("ci", *kk->type)) {
      if (strcspn(rr+(*rr=='-'), "0123456789") ||
        (ii = atoi(rr))<min || ii>max) kt = kk;
      else if (*kk->type=='i') bump(&kk->value, &rr);
      else {
        while (ii--) kk = kk->next;
        set_val(kk, "y");
      }
    } else if (*kk->type=='s') bump(&kk->value, &rr);
    else if (strchr("yn", (*rr = tolower(*rr)))) {
      rr[1] = 0;
      bump(&kk->value, &rr);
    } else kt = kk;
    free(rr);
  }


  // Write .config contents to stdout
  t = time(0);
  strftime(buf, sizeof(buf), "%c", localtime(&t));
  printf("# %s\n\n", buf);

  for (kk = kc; kk; kk = kk->next) {
    if (!strcmp(kk->type, "menu") || !strcmp(kk->type, "comment"))
      printf("\n#\n# %s\n#\n", kk->prompt ? : "");
    if (!(ss = kk->symbol)) continue;
    if (*kk->type=='b') {
      printf((depends(kc, kk) && value(kk))
        ? "CONFIG_%s=y\n" : "# CONFIG_%s is not set\n", ss);
    } else if (*kk->type=='s')
      printf("CONFIG_%s=\"%s\"\n", ss, kk->value ? : kk->def ? : "");
    else printf("CONFIG_%s=%d\n", ss, value(kk));
  }
}
