/* core/operatorgate.h — requirePlatformOperator gate (split from w4api).
 * PLATFORM_OPERATOR_IDS allowlist vs the identity provider's `sub`. Operators
 * are recognised by user id only (2026-12-12): there is no e-mail arm and no
 * break-glass token.
 * 0 allow; -401 no user; -1403 not configured; -403 not an operator. */
#ifndef JO_OPERATORGATE_H
#define JO_OPERATORGATE_H
#include "auth.h"
int opgate_check(const auth_user *u);
#endif
