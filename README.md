# Overview

## xish — eXcellent Interprocess Communication Shell

xish is a Unix-style command-line shell implemented in C as part of CIS*3050 (Systems Programming). The project focuses on low-level operating system concepts, particularly process creation, interprocess communication (IPC), and signal handling, while closely mirroring the behaviour of modern Unix shells.

The shell supports running commands in both the foreground and background using fork, exec, and wait, along with full job control and clean termination handling. Background processes can be interrupted explicitly using a built-in intr command, and the shell responds to SIGINT (Ctrl+C) by safely relaying signals to all active child processes, cleaning up zombies, and exiting gracefully.

xish implements pipe-based command chaining, allowing the output of one process to be passed directly into another through arbitrary-length pipelines. It also includes variable assignment and substitution, POSIX globbing using glob(3), and essential built-in commands such as cd, pwd, and exit.

Special attention was given to resource management and robustness, including proper file descriptor handling, memory safety (validated with Valgrind), and correct cleanup of child processes. A lightweight automated testing framework using scripted input/output comparison ensures correctness across features such as piping, background execution, signal handling, and substitution.

This project demonstrates practical experience with Unix system calls, shell internals, and defensive systems programming techniques, providing a strong foundation in operating system–level software development.