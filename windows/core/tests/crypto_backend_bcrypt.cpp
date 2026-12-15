#include "bcrypt_crypto.h"
#include "test_util.h"

const phonecam::ICrypto& testutil::crypto() {
  static const auto c = phonecam::make_bcrypt_crypto();
  return *c;
}
