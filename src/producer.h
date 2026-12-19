/* Üretici thread'i. */
#ifndef PRODUCER_H
#define PRODUCER_H

/* Thread fonksiyonu. arg, buffer.h'deki thread_arg_t yapısını gösterir.
   Süre bitene kadar periyodu aralığıyla çıkış tamponuna benzersiz tamsayılar ekler. */
void *producer_run(void *arg);

#endif
