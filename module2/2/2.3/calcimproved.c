#include <math.h>
#include <stdio.h>
#include "calcimproved.h"

int main(void) {
    float a = 0, b = 0;
    int cmd = 1;

    while (cmd) {
        printf("Menu\n");
        for (int i = 0; i < operations_count; i++)
            printf("%d. %s\n", i + 1, operations[i].title);
        printf("0. Exit\n");
        printf("Enter Option: ");
        if (scanf("%d", &cmd) != 1) break;
        fseek(stdin, 0, SEEK_END);
        if (cmd == 0) break;
        if (cmd < 1 || cmd > operations_count) {
            printf("Unknown option\n");
            continue;
        }
        printf("Enter your numbers: ");
        if (scanf("%f %f", &a, &b) != 2) break;
        b = operations[cmd - 1].fn(a, b);
        if (b != INFINITY) printf("Result: %f\n ", b);
        else printf("Can't divide by zero\n");
    }
    return 0;
}
