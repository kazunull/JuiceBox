#pragma once
#include <stdint.h>
#include "api.h"

typedef struct {
    char path[600], answer[4][256];
    int correct;
} QuizQuestion;
int quiz_active(void);
/* Tagesrunde: der Server kennt die Loesung und wertet jede Antwort. missed = -1 ohne Fehlversuch. */
enum { QUIZ_ROUNDS = 10, QUIZ_LONG = 0, QUIZ_RETRY, QUIZ_RIGHT, QUIZ_WRONG, QUIZ_LATE };
/* Aktionen statt einer Antwort 0 bis 3 */
enum { QUIZ_LISTEN = -1, QUIZ_TIMEOUT = -2, QUIZ_NEXT = -3 };
/* Erste und jede weitere Frage. left = Sekunden bis zum Ende der Bedenkzeit. */
void quiz_enter_cup(const QuizQuestion *question, int round, int score, int seconds, int missed, int left);
int quiz_round(void);
int quiz_cup_action(int *pick);         /* einmalig 1: Antwort oder Aktion an den Server */
void quiz_cup_result(int result, int correct, int score);
void quiz_cup_failed(void);             /* nicht angekommen: X sendet dasselbe noch einmal */
void quiz_enter(const ApiTrack *tracks, int count);
void quiz_leave(void);
void quiz_input(uint32_t pressed, uint32_t repeat);
void quiz_draw(void);
