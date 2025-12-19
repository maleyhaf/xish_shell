#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <stdbool.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <glob.h>

#include "xish_run.h"
#include "xish_tokenize.h"
#include <bits/waitflags.h>

// global variables to manage jobs
static Job jobs[MAXCOMMANDSINPIPE];
static int nJobs = 0;
static int nextJobId = 1;
// to keep track of foreground child
static pid_t foreChild = -1;

// track variables
static Var variables[128];
static int nVariables = 0;

/*
	SIGNAL HANDLER - for SIGINT and replaying it to the children
*/
void handle_sigint(int sig_num)
{
	int nChildren = 0;

	// sending SIGINT to foreground child if exists
	if (foreChild != -1)
	{
		kill(foreChild, SIGINT);
		fprintf(stderr, "\nSIGINT sent to child(%d)\n", foreChild);
		nChildren++;
	}

	// sending SIGINT to all children in the background
	for (int i = 0; i < nJobs; i++)
	{
		kill(jobs[i].pid, SIGINT);
		fprintf(stderr, "\nSIGINT sent to child(%d)\n", jobs[i].pid);
		nChildren++;
	}

	// ensure all zombie children are reaped
	while (waitpid(-1, NULL, WNOHANG) > 0)
		;

	// cleaning and freeing any variables
	if (nVariables > 0)
	{
		for (int i = 0; i < nVariables; i++)
		{
			free(variables[i].var);
			free(variables[i].value);
		}
		nVariables = 0;
	}

	fprintf(stderr, "\nInterrupt recieved and relayed to %d children.\n", nChildren);
	fprintf(stderr, "Exiting because of interrupt.\n");

	exit(2);
}

/*
	HELPER FUNCTION - to clean up vars
*/

/**
 * Print a prompt if the input is coming from a TTY
 */
static void prompt(FILE *pfp, FILE *ifp)
{
	if (isatty(fileno(ifp)))
	{
		fputs(PROMPT_STRING, pfp);
		fflush(pfp);
	}
}

/*
	HELPER - To finish background jobs when looping
*/
static void checkBackgroundJobs(FILE *ofp)
{
	pid_t child;
	int status;

	// check for any finished background jobs
	for (int i = 0; i < nJobs; i++)
	{
		child = waitpid(jobs[i].pid, &status, WNOHANG);
		if (child == jobs[i].pid)
		{
			// different status from child
			if (WIFSIGNALED(status))
			{
				fprintf(ofp, "Child(%d) crashed\n", child);
			}
			else if (WIFEXITED(status))
			{
				if (WEXITSTATUS(status) == 0)
				{
					fprintf(ofp, "Child(%d) exited -- success (%d)\n", child, WEXITSTATUS(status));
				}
				else
				{
					fprintf(ofp, "Child(%d) exited -- failure (%d)\n", child, WEXITSTATUS(status));
				}
			}

			// removing done job from jobs list
			for (int j = i; j < nJobs - 1; j++)
			{
				jobs[j] = jobs[j + 1];
			}
			nJobs--;
			i--;
		}
	}

	fflush(ofp);
	fflush(stderr);
}

/*
	HELPER FUNCTION - to split the commands if pipes are involved
*/
int tokensSplitByPipe(char **const tokens, int nTokens, char ***commands)
{
	int nCommands = 0;

	// first command always starts at 0
	// allocating memory for it
	commands[nCommands] = tokens;
	nCommands++;

	for (int i = 0; i < nTokens; i++)
	{
		if (strcmp(tokens[i], "|") == 0)
		{
			// replace pipe with NULL to separate commands
			tokens[i] = NULL;
			commands[nCommands] = &tokens[i + 1];
			nCommands++;

			// new array for next command
			// commands[nCommands-1] = &tokens[i + 1];
		}
	}

	return nCommands;
}

/*
	HELPER FUNCTION - this is for creating a single string out of tokens
*/
char *stringOutput(char **input)
{
	size_t total_len = 0;

	// calc the length of chars
	for (int i = 0; input[i] != NULL; i++)
	{
		total_len += strlen(input[i]) + 1; // +1 for space or null terminator
	}

	// the result will have to be allocated to store
	char *string = malloc(total_len + 1);
	if (string == NULL)
	{
		fprintf(stderr, "Memory allocation failed\n");
		exit(EXIT_FAILURE);
	}

	// building the string
	string[0] = '\0';
	for (int i = 0; input[i] != NULL; i++)
	{
		strcat(string, input[i]);
		if (input[i + 1] != NULL)
		{
			strcat(string, " ");
		}
	}

	return string;
}

/*
	HELPER FUNCTION - to perform any substitution of variables
*/
void subsituteVariables(char **const tokens, int *nTokens)
{
	// loop thru the tokens to find any subs needed
	for (int i = 0; i < *nTokens; i++)
	{
		int lenToken = strlen(tokens[i]);

		//for variable substritution; must be in the form ${VAR}
		if (tokens[i][0] == '$' && tokens[i][1] == '{' && tokens[i][lenToken - 1] == '}')
		{
			// found a variable to substitute
			char varName[lenToken - 2];						  // -2 for ${}
			strncpy(varName, &tokens[i][2], lenToken - 3); // -3 for ${} and null terminator
			varName[lenToken - 3] = '\0';

			// search for the variable in the list
			for (int j = 0; j < nVariables; j++)
			{
				if (strcmp(variables[j].var, varName) == 0)
				{
					// found the variable, substitute
					tokens[i] = malloc(strlen(variables[j].value) + 1);
					strcpy(tokens[i], variables[j].value);
					break;
				}
			}
		}

		// to perform globing after variable expansion
		// search for *, ?, or [ in the token
		if (strchr(tokens[i], '*') != NULL || strchr(tokens[i], '?') != NULL || strchr(tokens[i], '[') != NULL){
			glob_t glob_result;
			
			int ret = glob(tokens[i], 0, NULL, &glob_result);

			// if  matches are found
			if(ret == 0 && glob_result.gl_pathc > 0){
				// add extra shift
				int extra = glob_result.gl_pathc - 1;
				// shift tokens to the right to make space
				for (int j = *nTokens - 1; j > i; j--){
					tokens[j + extra] = tokens[j];
				}
				*nTokens += extra;

				// replacing with matched paths
				for (size_t j = 0; j < glob_result.gl_pathc; j++){
					tokens[i + j] = malloc(strlen(glob_result.gl_pathv[j]) + 1);
					strcpy(tokens[i + j], glob_result.gl_pathv[j]);
				}
				i += extra;
			}

			//free(&glob_result);
		}
	}
}

/*
	HELPER FUNCTION - to check and assign variables
*/
int checkAndAssignVariable(char **const tokens, int nTokens)
{
	int ifFound = 0;

	if (nTokens > 2)
	{

		char **tempVar[2];
		for (int i = 0; i < nTokens; i++)
		{

			if (strcmp(tokens[i], "=") == 0)
			{
				// found assignment
				ifFound = 1;

				// check boundry
				if (i == 0)
				{
					fprintf(stderr, "Error: No variable name provided before '='\n");
					return -1;
				}
				if (i == nTokens - 1)
				{
					fprintf(stderr, "Error: No value provided after '='\n");
					return -1;
				}

				// point to the left of = (variable name)
				tokens[i] = NULL; // split the tokens
				tempVar[0] = tokens;

				// point tot the right of = (value)
				tempVar[1] = &tokens[i + 1];

				// sending the value to see if there is any subs needed
				int nVal = nTokens - (i + 1);
				subsituteVariables(tempVar[1], &nVal);

				tokens[nTokens] = NULL; // ensure the end of tokens

				// building them into strings
				char *varName = stringOutput(tempVar[0]);
				char *varValue = stringOutput(tempVar[1]);

				// check if variable already exists
				for (int j = 0; j < nVariables; j++)
				{
					if (strcmp(variables[j].var, varName) == 0)
					{
						// update value
						free(variables[j].value); // free old value
						variables[j].value = malloc(strlen(varValue) + 1);
						strcpy(variables[j].value, varValue);
						free(varName);
						return ifFound;
					}
				}

				// if not found then add
				variables[nVariables].var = malloc(strlen(varName) + 1);
				variables[nVariables].value = malloc(strlen(varValue) + 1);
				strcpy(variables[nVariables].var, varName);
				strcpy(variables[nVariables].value, varValue);
				nVariables++;

				break;
			}
		}
	}

	return ifFound;
}

/*
	HELPER FUNCTION - display command exiting message
*/
void displayStatusMessage(FILE *ofp, pid_t pid, int status){
	if (WIFSIGNALED(status))
	{
		fprintf(ofp, "Child(%d) crashed\n", pid);
		foreChild = -1; // reset foreground child
	}
	else if (WIFEXITED(status))
	{
		if (WEXITSTATUS(status) == 0)
		{
			fprintf(ofp, "Child(%d) exited -- success (%d)\n", pid, WEXITSTATUS(status));
			foreChild = -1; // reset foreground child
		}
		else
		{
			fprintf(ofp, "Child(%d) exited -- failure (%d)\n", pid, WEXITSTATUS(status));
			foreChild = -1; // reset foreground child
		}
	}
}

/**
 * Actually do the work
 */
int execFullCommandLine(
	 FILE *ofp,
	 char **const tokens,
	 int nTokens,
	 int verbosity)
{
	// needed variables to work processes
	int status;
	bool bkgnd = false;
	int fd_output = fileno(ofp);

	// check variables
	int varAssign = checkAndAssignVariable(tokens, nTokens);
	if (varAssign)
	{
		//debug; print each var
		if (verbosity > 0)
		{
			fprintf(stderr, "Variable Assignment:\n");
			for (int i = 0; i < nVariables; i++)
			{
				fprintf(stderr, "  %s = %s\n", variables[i].var, variables[i].value);
			}
		}
		return 1;
	}
	else if (varAssign == -1)
	{
		exit(EXIT_FAILURE);
	}

	// perform any substitutions needed
	subsituteVariables(tokens, &nTokens);

	// for each command
	char **commands[MAXCOMMANDSINPIPE];
	int nCommands = tokensSplitByPipe(tokens, nTokens, commands);
	pid_t pids[nCommands];

	// updated verbosity output to match split commands
	if (verbosity > 0)
	{
		if (nCommands > 1)
		{
			fprintf(stderr, " + (split into %d commands)\n", nCommands);
			for (int i = 0; i < nCommands; i++)
			{
				fprintf(stderr, "   Command %d: ", i + 1);
				fprintfTokens(stderr, commands[i], 1);
				fprintf(stderr, "\n");
			}
		}
		else
		{
			fprintf(stderr, " + ");
			fprintfTokens(stderr, tokens, 1);
		}
	}

	// check for background process
	if (nTokens > 0 && strcmp(tokens[nTokens - 1], "&") == 0)
	{
		bkgnd = true;
		// remove & from tokens
		tokens[nTokens - 1] = NULL;
		nTokens--;
	}

	// FOR PIPES EXECUTION
	int fds[nCommands - 1][2];
	// create pipes
	for (int i = 0; i < nCommands - 1; i++)
	{
		if (pipe(fds[i]) == -1)
		{
			perror("pipe");
			exit(EXIT_FAILURE);
		}
	}

	// fork each command
	for (int i = 0; i < nCommands; i++)
	{
		pids[i] = fork();
		if (pids[i] < 0)
		{
			fprintf(stderr, "Command Failure: '%s'\n", commands[i]);
		}
		if (pids[i] == 0)
		{
			// child process

			// if not the first command, get input from previous pipe
			if (i > 0)
			{
				dup2(fds[i - 1][0], STDIN_FILENO);
			}

			// if not the last command, output to next pipe
			if (i < nCommands - 1)
			{
				dup2(fds[i][1], STDOUT_FILENO);
			} else{
				//last command
				if(ofp != stdout){
					dup2(fd_output, STDOUT_FILENO);
				}
			}

			// close all pipe fds in child
			for (int j = 0; j < nCommands - 1; j++)
			{
				close(fds[j][0]);
				close(fds[j][1]);
			}

			execvp(commands[i][0], commands[i]);
			// if execvp returns, it must have failed
			fprintf(stderr, "Command Failure: '%s'\n", commands[i][0]);
			exit(EXIT_FAILURE);
		}
	}

	// parent process

	// close all pipe fds in parent
	for (int i = 0; i < nCommands - 1; i++)
	{
		close(fds[i][0]);
		close(fds[i][1]);
	}

	//  for all children
	for (int i = 0; i < nCommands; i++)
	{
		// keeping track of jobs
		if (bkgnd)
		{
			jobs[nJobs].jobID = nextJobId++;
			jobs[nJobs].pid = pids[i];
			nJobs++;
			fprintf(ofp, "Job(%d) of Child(%d) started\n", jobs[nJobs - 1].jobID, jobs[nJobs - 1].pid);
		}
		else
		{
			// setting the foreground child
			foreChild = pids[i];
			pids[i] = waitpid(pids[i], &status, 0);

			// different status from child
			displayStatusMessage(ofp, pids[i], status);
			foreChild = -1;
		}
	}

	return 1;
}

/**
 * Load each line and perform the work for it
 */
int runScript(
	 FILE *ofp, FILE *pfp, FILE *ifp,
	 const char *filename, int verbosity)
{
	char linebuf[LINEBUFFERSIZE];
	char *tokens[MAXTOKENS];
	int lineNo = 1;
	int nTokens, executeStatus = 0;

	// setting up signal handler for SIGINT
	signal(SIGINT, handle_sigint);

	fprintf(stderr, "SHELL PID %ld\n", (long)getpid());

	prompt(pfp, ifp);
	while ((nTokens = parseLine(ifp,
										 tokens, MAXTOKENS,
										 linebuf, LINEBUFFERSIZE, verbosity - 3)) > 0)
	{
		lineNo++;

		if (nTokens > 0)
		{

			executeStatus = execFullCommandLine(ofp, tokens, nTokens, verbosity);
			if (executeStatus < 0)
			{
				fprintf(stderr, "Failure executing '%s' line %d:\n    ",
						  filename, lineNo);
				fprintfTokens(stderr, tokens, 1);
				return executeStatus;
			}
		}

		// check for any finished background jobs
		checkBackgroundJobs(ofp);
		prompt(pfp, ifp);
	}

	return (0);
}

/**
 * Open a file and run it as a script
 */
int runScriptFile(FILE *ofp, FILE *pfp, const char *filename, int verbosity)
{
	FILE *ifp;
	int status;

	ifp = fopen(filename, "r");
	if (ifp == NULL)
	{
		fprintf(stderr, "Cannot open input script '%s' : %s\n",
				  filename, strerror(errno));
		return -1;
	}

	status = runScript(ofp, pfp, ifp, filename, verbosity);
	fclose(ifp);
	return status;
}
