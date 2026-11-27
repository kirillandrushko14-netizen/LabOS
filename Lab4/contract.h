#ifndef CONTRACT_H
#define CONTRACT_H

float sin_integral(float a, float b, float e);

float cos_derivative(float a, float dx);

typedef float (*sin_integral_func)(float, float, float);
typedef float (*cos_derivative_func)(float, float);

#endif
