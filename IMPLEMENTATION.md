# IMPLEMENTATION.md

## Variable Handling and Management

Variables are tracked using a global array of structs (`variables[128]`) where each struct stores a variable name (`var`) and its value (`value`).

When the user types a line like:

```
animal = cat
```

the command line is tokenized, and `checkAndAssignVariable()` checks for the `=` symbol. Tokens before `=` are joined into the variable name, and tokens after `=` are joined into the variable value using `stringOutput()`. If the variable already exists, its value is replaced; otherwise, a new entry is created in the array.

During execution, `substituteVariables()` is run before launching commands. It scans each token and, if a token is in the form `${VAR}`, the variable name is extracted and looked up in the array. If found, the token is replaced with the stored value.

---

## Piping

Pipes are supported using a chain of forked processes and connected file descriptors.

* The command line is split by `|` into multiple subcommands using `tokensSplitByPipe()`.
* For each subcommand, a child process is forked. If it is not the first command, it reads from the previous pipe; if it is not the last command, it writes into the next pipe. This is done using `dup2()` on the correct pipe file descriptors.
* Each child then calls `execvp()` to execute its part of the pipeline.
* The parent closes unused pipe ends and waits for foreground jobs or tracks background jobs.

This design allows chaining multiple commands (e.g. `ls | grep .c | sort`) with information passed correctly through the pipe chain.

---

## Globbing

Globbing is performed after variable substitution inside `substituteVariables()`.

* Each token is checked for globbing metacharacters (`*`, `?`, `[]`) using `strchr()`.
* If found, `glob()` is called on the token.
* When matches are found, the original token is replaced with the list of expanded filenames. Tokens are shifted to make room for the additional matches.

This allows commands like:

```
echo *.c
```

to expand into a list of C source files in the current directory.

---

## Signals

Signals are managed with a custom handler for `SIGINT`.

* The shell tracks the PID of the current foreground process (`foreChild`) and all background jobs in a `jobs` array.
* When `SIGINT` is received, it is relayed to both the foreground child (if present) and all background jobs using `kill()`.
* The shell also reaps zombie processes using `waitpid(-1, …, WNOHANG)`.
* In addition, the signal handler frees memory associated with variables before exiting cleanly.

---

## Challenges

Several parts of this assignment were particularly challenging:

* **Piping:** Setting up the correct chain of file descriptors for multiple commands was initially confusing, especially ensuring that each child only inherited the correct pipe ends.
* **Job tracking:** Keeping track of background processes and reaping them correctly took significant effort to implement.
* **Variable handling:** Designing a system to both store variables and perform substitution required careful thought, particularly to handle updates to existing variables and to integrate globbing cleanly.
* **Globbing:** Shifting tokens dynamically to insert multiple filenames for a single pattern was error-prone and required careful memory management.

Additionally, I was **unable to fully integrate some built-in commands**. For example, `pwd` works, but `cd` does not, since directory changes must be done in the parent process rather than in a child after `fork()`. This remains incomplete in my implementation.
