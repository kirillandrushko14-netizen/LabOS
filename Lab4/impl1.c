#include "contract.h"
#include <math.h>

float sin_integral(float a, float b, float e) {
  if (e <= 0.0f || a == b)
    return 0.0f;
  if (a > b)
    return -sin_integral(b, a, e);

  double sum = 0.0;
  long n = (long)((b - a) / e);

  for (long i = 0; i < n; ++i) {
    double x = (double)a + (double)i * e;
    sum += sin(x) * e;
  }

  double x = (double)a + (double)n * e;
  if (x < b)
    sum += sin(x) * (b - x);

  return (float)sum;
}

float cos_derivative(float a, float dx) {
  return (cosf(a + dx) - cosf(a)) / dx;
}
