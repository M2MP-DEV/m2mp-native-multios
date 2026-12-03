<!-- SPDX-License-Identifier: MIT -->
# MariaDB for a stack

`stackctl` makes a private MariaDB instance for each stack, under the stack's instance folder:

| Path | Content |
|---|---|
| `db/my.cnf` | generated at every start from `stack.toml` (port, `[database] options`) |
| `db/data/` | the data folder |
| `run/mariadb.sock` | the socket; the instance also listens on `127.0.0.1:<port>`, nowhere else |
| `secrets/root.cnf` | the root password, mode 600; it is never printed or put on a command line |
| `logs/db.log` | the server log, rotated like the others |

The server, the client and the install script are looked for in `[database] basedir`, then
`$M2NATIVE_MARIADB_BASEDIR`, then `PATH` (names `mariadbd`/`mysqld`, `mariadb-install-db`/`mysql_install_db`,
`mariadb`/`mysql`, `mariadb-dump`/`mysqldump`).

MariaDB does not start as root. Run `stackctl` as a normal user; where that is not possible (a container),
name the account in `[database] options`, for example `options = ["user=mysql"]`. Without it `stackctl` stops
before the start with that message.

    stackctl db init            # data folder and password (the first `start` does this too)
    stackctl db dump all.sql.gz
    stackctl db import all.sql.gz
    stackctl db shell
