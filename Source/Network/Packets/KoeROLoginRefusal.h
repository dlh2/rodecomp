#ifndef RAGNAROK_SOURCE_NETWORK_PACKETS_KOEROLOGINREFUSAL_H
#define RAGNAROK_SOURCE_NETWORK_PACKETS_KOEROLOGINREFUSAL_H

#include "Network/Packets/ModeResultEnums.h"

inline const char* DescribeKoeROLoginRefusal(unsigned char reason) {
  switch (reason) {
  case REFUSE_INVALID_ID:
    return "Unknown account.";
  case REFUSE_INVALID_PASSWD:
    return "Incorrect password.";
  case REFUSE_ID_EXPIRED:
    return "This account ID is no longer valid.";
  case REFUSE_NOT_CONFIRMED:
  case REFUSE_BAN_BY_DBA:
  case REFUSE_BAN_BY_GM:
    return "Access to this account is restricted.";
  case REFUSE_INVALID_VERSION:
    return "The server rejected this client version.";
  case REFUSE_BLOCK_TEMPORARY:
  case REFUSE_TEMP_BAN_FOR_DBWORK:
  case REFUSE_TEMP_BAN_HACKING_INVESTIGATION:
  case REFUSE_TEMP_BAN_BUG_INVESTIGATION:
    return "Access to this account is temporarily restricted.";
  case REFUSE_BILLING_NOT_READY:
    return "The login server is temporarily limiting access.";
  case REFUSE_DELETED_ACCOUNT:
    return "This account was deleted.";
  default:
    return "The KoeRO login server refused this request.";
  }
}

#endif
