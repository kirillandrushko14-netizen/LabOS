#include "contract.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef __APPLE__
#define EXT ".dylib"
#else
#define EXT ".so"
#endif

static const char *LIB_PATHS[2] = {"./libimpl1" EXT, "./libimpl2" EXT};

static void *lib = NULL;
static int current = 0;
static sin_integral_func f_integral = NULL;
static cos_derivative_func f_derivative = NULL;

static void out(const char *s) {
  ssize_t r = write(STDOUT_FILENO, s, strlen(s));
  (void)r;
}

static int load_library(int idx) {
  if (lib) {
    dlclose(lib);
    lib = NULL;
  }

  lib = dlopen(LIB_PATHS[idx], RTLD_LOCAL | RTLD_NOW);
  if (!lib) {
    out("error: не удалось загрузить библиотеку: ");
    out(dlerror());
    out("\n");
    return -1;
  }
  f_integral = (sin_integral_func)dlsym(lib, "sin_integral");
  f_derivative = (cos_derivative_func)dlsym(lib, "cos_derivative");
  if (!f_integral || !f_derivative) {
    out("error: в библиотеке нет нужных функций\n");
    dlclose(lib);
    lib = NULL;
    return -1;
  }
  return 0;
}

int main(void) {
  char line[256], buf[256];

  if (load_library(current) != 0)
    return EXIT_FAILURE;
  snprintf(buf, sizeof(buf),
           "Программа №2 (dlopen). Загружена: %s\n"
           "Команды: 0 | 1 A B E | 2 A DX | q\n",
           LIB_PATHS[current]);
  out(buf);

  while (fgets(line, sizeof(line), stdin)) {
    int cmd;
    if (sscanf(line, "%d", &cmd) != 1) {
      if (line[0] == 'q')
        break;
      out("Неизвестная команда\n");
      continue;
    }
    if (cmd == 0) {
      int next = 1 - current;
      if (load_library(next) != 0) {
        load_library(current);
        continue;
      }
      current = next;
      snprintf(buf, sizeof(buf), "Переключено на: %s\n", LIB_PATHS[current]);
      out(buf);
    } else if (cmd == 1) {
      float a, b, e;
      if (sscanf(line, "%*d %f %f %f", &a, &b, &e) != 3) {
        out("Нужно: 1 A B E\n");
        continue;
      }
      snprintf(buf, sizeof(buf), "sin_integral = %.6f\n", f_integral(a, b, e));
      out(buf);
    } else if (cmd == 2) {
      float a, dx;
      if (sscanf(line, "%*d %f %f", &a, &dx) != 2) {
        out("Нужно: 2 A DX\n");
        continue;
      }
      snprintf(buf, sizeof(buf), "cos_derivative = %.6f\n",
               f_derivative(a, dx));
      out(buf);
    } else {
      out("Неизвестная команда\n");
    }
  }
  if (lib)
    dlclose(lib);
  return 0;
}
