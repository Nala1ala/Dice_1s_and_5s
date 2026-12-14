#ifndef LOGGER_H
#define LOGGER_H

#include "server_structs.h"

char *create_new_log_file(void);
void log_messagef(ServerContext *ctx, int level, const char *format, ...);
void log_message(ServerContext *ctx, const char *message, int level);

#endif