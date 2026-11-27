#include "contract.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void out(const char *s) {
  ssize_t r = write(STDOUT_FILENO, s, strlen(s));
  (void)r;
}

int main(void) {
  char line[256], buf[256];
  out("Программа №1 (линковка). Команды: 1 A B E | 2 A DX | q\n");

  while (fgets(line, sizeof(line), stdin)) {
    int cmd;
    if (sscanf(line, "%d", &cmd) != 1) {
      if (line[0] == 'q')
        break;
      out("Неизвестная команда\n");
      continue;
    }
    if (cmd == 1) {
      float a, b, e;
      if (sscanf(line, "%*d %f %f %f", &a, &b, &e) != 3) {
        out("Нужно: 1 A B E\n");
        continue;
      }
      snprintf(buf, sizeof(buf), "sin_integral = %.6f\n",
               sin_integral(a, b, e));
      out(buf);
    } else if (cmd == 2) {
      float a, dx;
      if (sscanf(line, "%*d %f %f", &a, &dx) != 2) {
        out("Нужно: 2 A DX\n");
        continue;
      }
      snprintf(buf, sizeof(buf), "cos_derivative = %.6f\n",
               cos_derivative(a, dx));
      out(buf);
    } else {
      out("Команда 0 в программе №1 не поддерживается\n");
    }
  }
  return 0;
}
