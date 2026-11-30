#include "calc.h"
#include <math.h>

float powa(float a, float b) {
    return pow(a, b);
}

#ifdef PLUGIN
const char plugin_name[] = "Power a by b";

float plugin_calc(float a, float b) {
    return powa(a, b);
}
#endif
