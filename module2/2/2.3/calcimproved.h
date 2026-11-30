#ifndef CALCIMPROVED_H
#define CALCIMPROVED_H

typedef float (*calc_fn)(float, float);

typedef struct {
    const char *title;
    calc_fn fn;
} Operation;

float sum(float a, float b);
float sub(float a, float b);
float mult(float a, float b);
float div(float a, float b);
float powa(float a, float b);

extern const Operation operations[];
extern const int operations_count;

#endif
