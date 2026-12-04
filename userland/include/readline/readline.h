#ifndef _READLINE_H
#define _READLINE_H
char *readline(const char *prompt);
int rl_on_new_line(void); void rl_redisplay(void); void rl_replace_line(const char *, int);
extern int rl_catch_signals;
#endif
