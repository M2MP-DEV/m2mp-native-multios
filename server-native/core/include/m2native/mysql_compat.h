/* SPDX-License-Identifier: MIT */
/*
 * Gaps between old libmysqlclient headers and MariaDB Connector/C or MySQL 8.
 * Include this instead of <mysql/mysql.h>.
 */
#ifndef M2NATIVE_MYSQL_COMPAT_H
#define M2NATIVE_MYSQL_COMPAT_H

#if defined(__has_include)
#if __has_include(<mysql/mysql.h>)
#include <mysql/mysql.h>
#elif __has_include(<mariadb/mysql.h>)
#include <mariadb/mysql.h>
#else
#include <mysql.h>
#endif
#else
#include <mysql/mysql.h>
#endif

/* MySQL 8 dropped my_bool; MariaDB Connector/C still declares it. */
#if defined(MYSQL_VERSION_ID) && MYSQL_VERSION_ID >= 80000 && !defined(MARIADB_PACKAGE_VERSION) \
    && !defined(MARIADB_BASE_VERSION)
#ifndef M2_MY_BOOL_DEFINED
#define M2_MY_BOOL_DEFINED
typedef bool my_bool;
#endif
#endif

/* Switches automatic reconnect on, as old code did with mysql_options(MYSQL_OPT_RECONNECT, &my_bool). */
static inline void m2_mysql_set_reconnect(MYSQL *m, int on)
{
    /* MYSQL_OPT_RECONNECT is an enumerator in both client libraries, so it cannot be tested with #if.
     * MySQL 8.0.34 and later deprecate it and print a warning; it still works there. */
    my_bool value = on ? 1 : 0;
    mysql_options(m, MYSQL_OPT_RECONNECT, &value);
}

#endif
