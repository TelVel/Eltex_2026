#include "calc.h"

float sum(float a, float b) {
    return a + b;
}

#ifdef PLUGIN
const char plugin_name[] = "Summary of two numbers";

float plugin_calc(float a, float b) {
    return sum(a, b);
}
#endif
