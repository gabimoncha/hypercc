// Use the header shipped alongside the unmodified Expo SQLite amalgamation.
#include "sqlite3.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int row(void *data, int count, char **values, char **names) {
    if (count != 2 || !values[0] || !values[1] || strcmp(names[0], "answer") ||
        strcmp(values[0], "42") || strcmp(values[1], "2")) return 1;
    ++*(int *)data;
    return 0;
}
static char *format(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char *result = exsqlite3_vmprintf(fmt, ap);
    va_end(ap);
    return result;
}
int main(void) {
    sqlite3 *db = 0;
    exsqlite3_stmt *stmt = 0;
    int rows = 0;
    if (strcmp(sqlite3_version, "3.53.3") || exsqlite3_libversion() != sqlite3_version ||
        sqlite3_temp_directory || sqlite3_data_directory) return 1;
    if (exsqlite3_open(":memory:", &db) != SQLITE_OK) return 2;
    if (exsqlite3_exec(db, "CREATE TABLE t(x); INSERT INTO t VALUES(19),(23);"
                          "CREATE VIRTUAL TABLE docs USING fts5(body);"
                          "INSERT INTO docs VALUES('blue fox'),('red fox'),('sky');"
                          "SELECT sum(x) AS answer, (SELECT count(*) FROM docs WHERE docs MATCH 'fox') FROM t",
                      row, &rows, 0) != SQLITE_OK || rows != 1) return 3;
    if (exsqlite3_prepare_v2(db, "SELECT sum(x)+?1 FROM t", -1, &stmt, 0) ||
        exsqlite3_bind_int(stmt, 1, 42) || exsqlite3_step(stmt) != SQLITE_ROW) return 4;
    int sum = exsqlite3_column_int(stmt, 0);
    if (sum != 84 || exsqlite3_step(stmt) != SQLITE_DONE || exsqlite3_finalize(stmt) || exsqlite3_close(db)) return 5;
    char *a = exsqlite3_mprintf("%s/%d/%.2f", sqlite3_version, sum, 3.25);
    char *b = format("%s/%d/%.2f", sqlite3_version, sum, 3.25);
    if (!a || !b || strcmp(a, "3.53.3/84/3.25") || strcmp(a, b)) return 6;
    puts(a);
    exsqlite3_free(a);
    exsqlite3_free(b);
    return 0;
}
