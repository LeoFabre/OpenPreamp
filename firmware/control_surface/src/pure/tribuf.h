// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// Triple buffer : l'ecrivain publie quand il veut, le lecteur prend toujours la derniere trame
// complete et garde son buffer le temps de la lire. Ni dechirure, ni attente de l'un par l'autre.
// Ne gere que les indices : l'appelant fournit les 3 buffers et rend chaque operation atomique
// vis a vis de l'autre role (section critique IRQ cote main ; tout tourne sur le coeur 0).
typedef struct {
    volatile int writer, latest, reader;
    volatile int fresh;
} tribuf_t;

void tribuf_init(tribuf_t* t);
void tribuf_writer_publish(tribuf_t* t);
int tribuf_reader_acquire(tribuf_t* t); // 1 si le lecteur vient de passer sur une trame neuve
