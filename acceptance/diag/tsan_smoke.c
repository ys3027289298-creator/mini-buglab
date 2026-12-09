#include <pthread.h>
#include <stdio.h>
int x;
void *t(void *a){ (void)a; x++; return 0; }
int main(void){
  pthread_t p; pthread_create(&p,0,t,0); x++; pthread_join(p,0);
  printf("x=%d\n", x); return 0;
}
