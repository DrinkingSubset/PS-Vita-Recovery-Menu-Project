#pragma once
/*
 * danger.h - 60-second confirmation for dangerous actions (v1.2.6)
 *
 * Shows what the action does, then counts down 60 seconds. X does nothing
 * until the countdown ends (so a stray or held press can never confirm);
 * after that a NEW press of X confirms. O cancels at any time.
 * Returns 1 = confirmed, 0 = cancelled.
 */

#define DANGER_SECONDS 60

int danger_confirm(const char *title, const char *const *lines, int n);
