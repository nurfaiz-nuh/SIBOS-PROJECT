#ifndef WEB_SESSION_LIMITS_H
#define WEB_SESSION_LIMITS_H

/*
 * Authentication session ceilings.
 *
 * Owner and Co-owner share one four-session pool. Admin has a separate
 * three-session pool. Members use the remaining two slots in the fixed
 * nine-session table. These are group-wide limits, not per-account limits.
 */
#define WEB_AUTH_SESSION_OWNER_CO_OWNER_LIMIT 4U
#define WEB_AUTH_SESSION_OWNER_LIMIT          WEB_AUTH_SESSION_OWNER_CO_OWNER_LIMIT
#define WEB_AUTH_SESSION_CO_OWNER_LIMIT       WEB_AUTH_SESSION_OWNER_CO_OWNER_LIMIT
#define WEB_AUTH_SESSION_ADMIN_LIMIT          3U
#define WEB_AUTH_SESSION_MEMBER_LIMIT         2U
#define WEB_AUTH_SESSION_LIMIT \
    (WEB_AUTH_SESSION_OWNER_CO_OWNER_LIMIT + WEB_AUTH_SESSION_ADMIN_LIMIT + \
     WEB_AUTH_SESSION_MEMBER_LIMIT)

/*
 * Remember-me records use the same shared Owner/Co-owner allocation and a
 * separate Admin allocation. These persistent records do not add live
 * sessions; restoring one consumes its normal role-group session slot.
 */
#define WEB_AUTH_REMEMBER_OWNER_CO_OWNER_LIMIT 4U
#define WEB_AUTH_REMEMBER_OWNER_LIMIT          WEB_AUTH_REMEMBER_OWNER_CO_OWNER_LIMIT
#define WEB_AUTH_REMEMBER_CO_OWNER_LIMIT       WEB_AUTH_REMEMBER_OWNER_CO_OWNER_LIMIT
#define WEB_AUTH_REMEMBER_ADMIN_LIMIT          3U
#define WEB_AUTH_REMEMBER_RECORD_LIMIT \
    (WEB_AUTH_REMEMBER_OWNER_CO_OWNER_LIMIT + WEB_AUTH_REMEMBER_ADMIN_LIMIT)

/* Protect internal heap headroom by pausing new Member sessions before the
 * emergency floor. Largest-block protection also catches fragmentation. */
#define WEB_AUTH_MEMBER_MIN_INTERNAL_FREE_BYTES       (6U * 1024U)
#define WEB_AUTH_MEMBER_MIN_LARGEST_BLOCK_BYTES       (4U * 1024U)
#define WEB_AUTH_MEMBER_EVICTION_IDLE_US              (5LL * 60LL * 1000000LL)

#endif /* WEB_SESSION_LIMITS_H */
