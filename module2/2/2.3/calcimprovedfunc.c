#include <math.h>
#include "calcimproved.h"

float sum(float a, float b) {
    return a + b;
}

float sub(float a, float b) {
    return a - b;
}

float mult(float a, float b) {
    return a * b;
}

float div(float a, float b) {
    if (b == 0) return INFINITY;
    return a / b;
}

float powa(float a, float b) {
    return pow(a, b);
}

const Operation operations[] = {
    {"Summary of two numbers", sum},
    {"Subtract b from a", sub},
    {"Multiply a and b", mult},
    {"Divide a by b", div},
    {"Power a by b", powa},
};

const int operations_count = sizeof(operations) / sizeof(operations[0]);
