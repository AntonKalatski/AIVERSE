#include <setjmp.h>
static void jump(jmp_buf env){longjmp(env,7);}
int test_longjmp(void){
    jmp_buf env;
    int result=setjmp(env);
    if(!result)jump(env);
    return result;
}
