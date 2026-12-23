/*
 * File and severity logger used by the server.
 * All log entries are UTF-8 text with a timestamp and severity prefix.
 */

#include "logger.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdarg.h>

char *create_new_log_file(void) {
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    char filename[100];
    if (t == NULL || strftime(filename, sizeof(filename), "ServerLog_%Y-%m-%d_%H-%M-%S.txt", t) == 0) {
        fprintf(stderr, "Failed to format log filename\n");
        return NULL;
    }

    char *path = malloc(strlen(filename) + 1);
    if (path == NULL) {
        perror("Failed to allocate log filename");
        return NULL;
    }
    strcpy(path, filename);

    FILE *file = fopen(path, "a");
    if (file == NULL) {
        perror("Failed to create log file");
        free(path);
        return NULL;
    }
    fclose(file);
    return path;
}

void log_messagef(ServerContext *ctx, int level, const char *format, ...) {
    char message[512];
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    log_message(ctx, message, level);
}

void log_message(ServerContext *ctx, const char *message, int level) {
    if (ctx == NULL || ctx->log_filename == NULL || message == NULL) {
        fprintf(stderr, "Logger context, filename, or message is NULL\n");
        return;
    }

    if (level < LOG_DEBUG || level >= LOG_LEVELS_COUNT) {
        fprintf(stderr, "Invalid log level: %d\n", level);
        return;
    }

    if (level < (int)(ctx->log_level)) {
        return;
    }

    FILE *file = fopen(ctx->log_filename, "a");
    if (file == NULL) {
        perror("Failed to open log file");
        return;
    }

    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    char timestamp[20];
    if (t == NULL || strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", t) == 0) {
        fclose(file);
        fprintf(stderr, "Failed to format log timestamp\n");
        return;
    }

    size_t message_length = strlen(message);
    fprintf(file, "[%s] [%s] %s", timestamp, log_level_str[level], message);
    if (message_length == 0 || message[message_length - 1] != '\n') {
        fputc('\n', file);
    }
    if (fclose(file) != 0) {
        perror("Failed to close log file");
    }
}