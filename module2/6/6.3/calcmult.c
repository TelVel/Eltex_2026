#include "calc.h"

float mult(float a, float b) {
    return a * b;
}

#ifdef PLUGIN
const char plugin_name[] = "Multiply a and b";

float plugin_calc(float a, float b) {
    return mult(a, b);
}
#endif
