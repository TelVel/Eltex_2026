#include "calc.h"
#include <math.h>

float div(float a, float b) {
    if (b == 0) return INFINITY;
    return a / b;
}

#ifdef PLUGIN
const char plugin_name[] = "Divide a by b";

float plugin_calc(float a, float b) {
    return div(a, b);
}
#endif
