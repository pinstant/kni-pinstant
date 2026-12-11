// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
extern int managed_probe_run(int);
static int stages[5], seen;
void probe_record(int stage,int value){if(stage>=1&&stage<=4){stages[stage]=value;seen|=1<<stage;}}
int probe_add(int a,int b){return a+b;}
int main(void){
    int result=managed_probe_run(123);
    if(result!=1141||seen!=30||stages[2]!=0||stages[3]!=1124)return 1;
    printf("HOST BOOTSTRAP PASS: C -> C# objects/arrays/virtual dispatch -> C, result=%d; no collector\n",result);
    return 0;
}
