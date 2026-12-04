#ifndef _HISTORY_H
#define _HISTORY_H
typedef struct _hist_entry { char *line; char *timestamp; void *data; } HIST_ENTRY;
extern int history_base, history_length;
void using_history(void); void add_history(const char *); void stifle_history(int);
int read_history(const char *); int write_history(const char *);
HIST_ENTRY *history_get(int); HIST_ENTRY **history_list(void);
#endif
