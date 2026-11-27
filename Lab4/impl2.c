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
    double x0 = (double)a + (double)i * e;
    double x1 = x0 + e;
    sum += (sin(x0) + sin(x1)) / 2.0 * e;
  }

  double x0 = (double)a + (double)n * e;
  if (x0 < b)
    sum += (sin(x0) + sin(b)) / 2.0 * (b - x0);

  return (float)sum;
}

float cos_derivative(float a, float dx) {
  return (cosf(a + dx) - cosf(a - dx)) / (2.0f * dx);
}
