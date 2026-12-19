/* Tüketici ve ara tüketici thread'i. */
#ifndef CONSUMER_H
#define CONSUMER_H

/* Thread fonksiyonu. arg, buffer.h'deki thread_arg_t yapısını gösterir.
   Thread'in out_buf değeri -1 değilse ara tüketici gibi çalışır. */
void *consumer_run(void *arg);

#endif
