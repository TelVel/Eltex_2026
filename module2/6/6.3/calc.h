#ifndef CALC_H
#define CALC_H

float sum(float a, float b);
float sub(float a, float b);
float mult(float a, float b);
float div(float a, float b);
float powa(float a, float b);

/*
 * Each shared library in lib/ is one menu item. Build it with -DPLUGIN.
 * The executable scans that directory and does not list operations itself.
 * A plugin exports:
 *   const char plugin_name[]  — menu line
 *   float plugin_calc(float, float)
 */
#ifdef PLUGIN
extern const char plugin_name[];
float plugin_calc(float a, float b);
#endif

#endif
