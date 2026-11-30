#include "calc.h"

float sub(float a, float b) {
    return a - b;
}

#ifdef PLUGIN
const char plugin_name[] = "Subtract b from a";

float plugin_calc(float a, float b) {
    return sub(a, b);
}
#endif
