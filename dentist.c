/*
 * ============================================================
 *  DENTIST PROBLEM
 *  An Extended Sleeping Barber Synchronisation Problem
 *
 *  Entities:
 *    - Dr. Smith       (dentist thread)
 *    - Receptionist    (modelled via semaphore)
 *    - N Patients      (patient threads)
 *
 *  Synchronisation Primitives Used:
 *    - POSIX Threads   (pthread_create, pthread_join)
 *    - Mutex Lock      (pthread_mutex_t) — protects shared counters
 *    - Semaphores      (sem_t)           — coordinates thread signalling
 *
 *  Compile : gcc -o dentist dentist.c -lpthread -Wall -Wextra
 *  Run     : ./dentist
 * ============================================================
 */

#define _XOPEN_SOURCE 600   /* expose usleep() under strict C11 */

#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <semaphore.h>
#include <unistd.h>
#include <time.h>

/* ── ANSI colour codes for readable terminal output ────────── */
#define RESET   "\033[0m"
#define BOLD    "\033[1m"
#define RED     "\033[1;31m"
#define GREEN   "\033[1;32m"
#define YELLOW  "\033[1;33m"
#define CYAN    "\033[1;36m"
#define MAGENTA "\033[1;35m"
#define BLUE    "\033[1;34m"
#define WHITE   "\033[1;37m"

/* ── Semaphores ─────────────────────────────────────────────── */
sem_t dentist_ready;        /* dentist signals it is ready (reserved/extensible) */
sem_t receptionist_ready;   /* binary semaphore: 1 = receptionist free           */
sem_t patient_arrived;      /* patient signals dentist to wake up                */
sem_t treatment_done;       /* dentist signals patient that treatment is complete */

/* ── Mutex ──────────────────────────────────────────────────── */
pthread_mutex_t chair_lock; /* protects waiting_patients and treated_count        */
pthread_mutex_t print_lock; /* serialises console output for clean display        */

/* ── Shared State ───────────────────────────────────────────── */
int waiting_patients  = 0; /* patients currently seated in waiting room           */
int total_chairs      = 0; /* total waiting chairs (set from user input)          */
int patients_to_process = 0; /* total patients expected (set from user input)     */
int treated_count     = 0; /* patients fully processed (treated OR turned away)   */
int turned_away_count = 0; /* patients who left due to no chairs                  */

/* ── Utility: thread-safe print ─────────────────────────────── */
#define tprint(fmt, ...) do { \
    pthread_mutex_lock(&print_lock); \
    printf(fmt, ##__VA_ARGS__); \
    fflush(stdout); \
    pthread_mutex_unlock(&print_lock); \
} while(0)

/* ── Utility: random sleep within range ─────────────────────── */
static void rand_sleep(int min_ms, int max_ms) {
    int ms = min_ms + rand() % (max_ms - min_ms + 1);
    usleep(ms * 1000);
}

/* ============================================================
 *  DENTIST THREAD
 *  - Sleeps (blocks on patient_arrived) when idle
 *  - Wakes when a patient signals
 *  - Treats patient, signals treatment_done
 *  - Exits when all patients have been processed
 * ============================================================ */
void* dentist_func(void* arg) {
    (void)arg; /* suppress unused parameter warning */

    tprint(GREEN "[Dentist] Dr. Smith is ready. Waiting for patients...\n" RESET);

    while (1) {
        /* ── Sleep until a patient arrives ── */
        tprint(CYAN "[Dentist] No patients. Dr. Smith is taking a nap...\n" RESET);
        sem_wait(&patient_arrived);   /* BLOCKS here — the "sleeping" state */

        /* ── Check termination condition (under mutex) ── */
        pthread_mutex_lock(&chair_lock);
        if (treated_count >= patients_to_process) {
            pthread_mutex_unlock(&chair_lock);
            tprint(GREEN "[Dentist] All patients done. Dr. Smith closing clinic.\n" RESET);
            break;
        }
        pthread_mutex_unlock(&chair_lock);

        /* ── Treat the patient ── */
        tprint(YELLOW "[Dentist] Waking up! Starting treatment...\n" RESET);
        rand_sleep(800, 1500);        /* variable treatment time 0.8–1.5 s */
        tprint(YELLOW "[Dentist] Treatment finished.\n" RESET);

        sem_post(&treatment_done);    /* signal patient: you are done        */
        sem_post(&dentist_ready);     /* signal availability (extensible)    */
    }

    pthread_exit(NULL);
}

/* ============================================================
 *  PATIENT THREAD
 *  - Calls receptionist first (serialised via semaphore)
 *  - Checks for a free chair
 *  - If chair found: sits, wakes dentist, waits for treatment
 *  - If no chair:    leaves immediately
 * ============================================================ */
void* patient_func(void* arg) {
    int id = *(int*)arg;
    free(arg);  /* free heap-allocated ID to prevent memory leak */

    tprint(BLUE "[Patient %2d] Arrived at clinic.\n" RESET, id);

    /* ── Step 1: Call receptionist for appointment ── */
    tprint(MAGENTA "[Patient %2d] Calling receptionist...\n" RESET, id);
    sem_wait(&receptionist_ready);   /* wait if another patient is on the phone */
    tprint(MAGENTA "[Patient %2d] Receptionist: appointment confirmed!\n" RESET, id);
    rand_sleep(100, 300);            /* brief call duration */
    sem_post(&receptionist_ready);   /* release receptionist for next patient   */

    /* ── Step 2: Check waiting room capacity ── */
    pthread_mutex_lock(&chair_lock);

    if (waiting_patients < total_chairs) {
        /* ── Chair available: sit down ── */
        waiting_patients++;
        tprint(WHITE "[Patient %2d] Taking a seat. Waiting room: %d/%d occupied.\n" RESET,
               id, waiting_patients, total_chairs);
        pthread_mutex_unlock(&chair_lock);

        /* ── Step 3: Wake the dentist ── */
        sem_post(&patient_arrived);

        /* ── Step 4: Wait for treatment to complete ── */
        sem_wait(&treatment_done);   /* BLOCKS until dentist finishes */

        /* ── Step 5: Leave after treatment ── */
        pthread_mutex_lock(&chair_lock);
        waiting_patients--;
        treated_count++;
        pthread_mutex_unlock(&chair_lock);

        tprint(GREEN "[Patient %2d] Treatment complete! Leaving the clinic. "
               "Have a nice day!\n" RESET, id);

    } else {
        /* ── No chair: leave immediately ── */
        tprint(RED "[Patient %2d] No chairs available (%d/%d full). "
               "Leaving without treatment.\n" RESET,
               id, waiting_patients, total_chairs);
        turned_away_count++;
        treated_count++;   /* count as processed so dentist can exit */
        pthread_mutex_unlock(&chair_lock);

        /* Wake dentist so it can run its exit check */
        sem_post(&patient_arrived);
    }

    return NULL;
}

/* ============================================================
 *  MAIN
 *  - Reads parameters
 *  - Initialises all primitives
 *  - Spawns dentist + patient threads
 *  - Joins all threads (clean shutdown)
 *  - Prints summary statistics
 * ============================================================ */
int main(void) {
    srand((unsigned int)time(NULL));

    int num_patients;

    printf(BOLD "\n╔══════════════════════════════════════════╗\n");
    printf(     "║   DENTIST PROBLEM — Thread Simulation    ║\n");
    printf(     "╚══════════════════════════════════════════╝\n\n" RESET);

    printf("Enter total number of patients : ");
    if (scanf("%d", &num_patients) != 1 || num_patients <= 0) {
        fprintf(stderr, "Invalid input.\n");
        return EXIT_FAILURE;
    }

    printf("Enter number of waiting chairs : ");
    if (scanf("%d", &total_chairs) != 1 || total_chairs <= 0) {
        fprintf(stderr, "Invalid input.\n");
        return EXIT_FAILURE;
    }

    patients_to_process = num_patients;

    printf(BOLD "\n[Main] Clinic opening with %d patient(s) and %d waiting chair(s).\n\n"
           RESET, num_patients, total_chairs);

    /* ── Initialise synchronisation primitives ── */
    sem_init(&dentist_ready,      0, 0); /* dentist not yet signalled    */
    sem_init(&receptionist_ready, 0, 1); /* 1 receptionist, starts free  */
    sem_init(&patient_arrived,    0, 0); /* no patients yet              */
    sem_init(&treatment_done,     0, 0); /* no treatments yet            */
    pthread_mutex_init(&chair_lock, NULL);
    pthread_mutex_init(&print_lock, NULL);

    /* ── Spawn dentist thread ── */
    pthread_t dentist_tid;
    pthread_create(&dentist_tid, NULL, dentist_func, NULL);

    /* ── Spawn patient threads ── */
    pthread_t *patients = malloc(num_patients * sizeof(pthread_t));
    if (!patients) {
        fprintf(stderr, "Memory allocation failed.\n");
        return EXIT_FAILURE;
    }

    for (int i = 0; i < num_patients; i++) {
        int *id = malloc(sizeof(int));
        if (!id) { fprintf(stderr, "malloc failed\n"); return EXIT_FAILURE; }
        *id = i + 1;
        pthread_create(&patients[i], NULL, patient_func, id);
        rand_sleep(150, 400); /* staggered arrivals — not all at once */
    }

    /* ── Wait for all patient threads to finish ── */
    for (int i = 0; i < num_patients; i++) {
        pthread_join(patients[i], NULL);
    }

    /* ── Send final wake-up so dentist exits its loop ── */
    sem_post(&patient_arrived);
    pthread_join(dentist_tid, NULL);

    /* ── Print summary ── */
    int treated = num_patients - turned_away_count;
    printf(BOLD "\n╔══════════════════════════════════════════╗\n");
    printf(     "║           CLINIC SUMMARY                 ║\n");
    printf(     "╠══════════════════════════════════════════╣\n");
    printf(     "║  Total patients           : %-4d          ║\n", num_patients);
    printf(     "║  Patients treated         : %-4d          ║\n", treated);
    printf(     "║  Patients turned away     : %-4d          ║\n", turned_away_count);
    printf(     "║  Waiting chairs           : %-4d          ║\n", total_chairs);
    printf(     "╚══════════════════════════════════════════╝\n\n" RESET);

    /* ── Cleanup ── */
    free(patients);
    sem_destroy(&dentist_ready);
    sem_destroy(&receptionist_ready);
    sem_destroy(&patient_arrived);
    sem_destroy(&treatment_done);
    pthread_mutex_destroy(&chair_lock);
    pthread_mutex_destroy(&print_lock);

    return EXIT_SUCCESS;
}
