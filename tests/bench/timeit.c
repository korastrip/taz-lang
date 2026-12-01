/* timeit: run a command several times and print min and median wall time in ms.
 *
 * usage: timeit [-c cache_base] runs cmd [args...]
 *   -c cache_base: before run i, set TAZ_CACHE_DIR and XDG_CACHE_HOME to
 *                  cache_base/i (a fresh, empty cache: measures cold runs)
 * Output (stdout): "min_ms median_ms". The command's stdout/stderr go to /dev/null.
 * Exit status 1 if any run of the command fails.
 */
#define _POSIX_C_SOURCE 200809L

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

int main(int argc, char **argv) {
    const char *cache = NULL;
    int argi = 1;
    long runs;
    long i;
    double *t;
    int failed = 0;

    if (argi + 1 < argc && strcmp(argv[argi], "-c") == 0) {
        cache = argv[argi + 1];
        argi += 2;
    }
    if (argc - argi < 2) {
        fprintf(stderr, "usage: timeit [-c cache_base] runs cmd [args...]\n");
        return 2;
    }
    runs = strtol(argv[argi++], NULL, 10);
    if (runs < 1) {
        runs = 1;
    }
    t = malloc(sizeof(double) * (size_t)runs);
    if (t == NULL) {
        return 2;
    }
    for (i = 0; i < runs; i++) {
        char dir[1024];
        double start;
        pid_t pid;
        int status = 0;
        if (cache != NULL) {
            snprintf(dir, sizeof dir, "%s/%ld", cache, i);
        }
        start = now_ms();
        pid = fork();
        if (pid < 0) {
            perror("fork");
            return 2;
        }
        if (pid == 0) {
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0) {
                dup2(nul, 0);
                dup2(nul, 1);
                dup2(nul, 2);
            }
            if (cache != NULL) {
                setenv("TAZ_CACHE_DIR", dir, 1);
                setenv("XDG_CACHE_HOME", dir, 1);
            }
            execvp(argv[argi], argv + argi);
            _exit(127);
        }
        waitpid(pid, &status, 0);
        t[i] = now_ms() - start;
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            failed = 1;
        }
    }
    qsort(t, (size_t)runs, sizeof(double), cmp_double);
    printf("%.2f %.2f\n", t[0], t[runs / 2]);
    free(t);
    return failed;
}
