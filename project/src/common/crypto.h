// 口令摘要与盐值（实验二包图：基础设施层的"口令哈希与
// 盐值"，
// 因为领域层的 Account.verifyPassword 也要用，故放在被各层引
// 用的公共契约里）。
// 不引第三方库，按 FIPS 180-4 自行实现 SHA-256（REQ-028）。
#ifndef SRC_COMMON_CRYPTO_H_
#define SRC_COMMON_CRYPTO_H_

#include <string>

namespace crypto {

// 标准 SHA-256，返回 64 位小写十六进制。
std::string Sha256Hex(const std::string& text);

// 生成 8 字节随机盐的十六进制串。
std::string MakeSalt();

// 口令存储值 = SHA256(盐 + 明文 + 盐)，重复 1000 轮抬高暴力破
// 解成本。
// 迭代次数写在这里，验收时要改口径只用改一处。
std::string HashPassword(const std::string& plain, const std::string& salt);

// 定长比较，避免通过耗时差异泄露信息。
bool SecureEqual(const std::string& a, const std::string& b);

}  // namespace crypto

#endif  // SRC_COMMON_CRYPTO_H_
