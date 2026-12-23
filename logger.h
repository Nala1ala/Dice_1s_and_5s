#ifndef LOGGER_H
#define LOGGER_H

#include "server_structs.h"

/* Creates a timestamped server log file and returns its heap-allocated path. */
char *create_new_log_file(void);
/* Formats a log entry and writes it at the supplied severity level. */
void log_messagef(ServerContext *ctx, int level, const char *format, ...);
/* Writes a complete log entry if it passes the context's severity threshold. */
void log_message(ServerContext *ctx, const char *message, int level);

#endif