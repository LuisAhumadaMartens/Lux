#include "umbra/theme/sigstore_bundle.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "gtest/gtest.h"

namespace umbra::theme {
namespace {

constexpr std::string_view kHash =
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=";

std::string Entry() {
  return std::string(R"({"logIndex":"7","logId":{"keyId":"AAECAw=="},)") +
         R"("kindVersion":{"kind":"hashedrekord","version":"0.0.1"},)" +
         R"("integratedTime":"1700000000",)" +
         R"("inclusionPromise":{"signedEntryTimestamp":"BAUG"},)" +
         R"("inclusionProof":{"logIndex":"3","rootHash":")" +
         std::string(kHash) + R"(","treeSize":"9","hashes":[")" +
         std::string(kHash) +
         R"("],"checkpoint":{"envelope":"origin\n9\nroot\n"}},)" +
         R"("canonicalizedBody":"e30="})";
}

std::string Signature(std::string_view entries) {
  return std::string(
             R"({"mediaType":"application/vnd.dev.sigstore.bundle.v0.3+json",)") +
         R"("verificationMaterial":{"certificate":{"rawBytes":"AQID"},)" +
         R"("tlogEntries":[)" + std::string(entries) + R"(],)" +
         R"("timestampVerificationData":{"rfc3161Timestamps":[)" +
         R"({"signedTimestamp":"MAA="}]}},)" +
         R"("messageSignature":{"messageDigest":{"algorithm":"SHA2_256",)" +
         R"("digest":")" + std::string(kHash) + R"("},"signature":"BwgJ"}})";
}

std::string Signature() { return Signature(Entry()); }

std::string Edited(std::string_view from, std::string_view to) {
  std::string text = Signature();
  const std::size_t found = text.find(from);
  EXPECT_NE(found, std::string::npos) << from;
  if (found != std::string::npos) {
    text.replace(found, from.size(), to);
  }
  return text;
}

TEST(SigstoreBundleTest, AMessageSignatureIsReadWithItsEvidence) {
  const SigstoreBundleRead read = ReadSigstoreBundle(Signature());

  ASSERT_EQ(read.form, SigstoreForm::kMessageSignature) << read.problem;
  EXPECT_TRUE(read.problem.empty());
  const SigstoreBundle& bundle = read.bundle;
  EXPECT_EQ(bundle.certificate, (ByteVector{1, 2, 3}));
  EXPECT_EQ(bundle.digest_algorithm, "SHA2_256");
  EXPECT_EQ(bundle.digest, ByteVector(32, 0));
  EXPECT_EQ(bundle.signature, (ByteVector{7, 8, 9}));
  ASSERT_EQ(bundle.timestamps.size(), 1U);
  EXPECT_EQ(bundle.timestamps[0], (ByteVector{0x30, 0}));
  ASSERT_EQ(bundle.entries.size(), 1U);
  const SigstoreLogEntry& entry = bundle.entries[0];
  EXPECT_EQ(entry.log_index, 7);
  EXPECT_EQ(entry.log_id, (ByteVector{0, 1, 2, 3}));
  EXPECT_EQ(entry.kind, "hashedrekord");
  EXPECT_EQ(entry.version, "0.0.1");
  EXPECT_EQ(entry.integrated_time, 1700000000);
  EXPECT_EQ(entry.signed_entry_timestamp, (ByteVector{4, 5, 6}));
  EXPECT_EQ(entry.body, (ByteVector{'{', '}'}));
  ASSERT_TRUE(entry.proof.has_value());
  EXPECT_EQ(entry.proof->log_index, 3);
  EXPECT_EQ(entry.proof->tree_size, 9);
  EXPECT_EQ(entry.proof->root_hash, ByteVector(32, 0));
  ASSERT_EQ(entry.proof->hashes.size(), 1U);
  EXPECT_EQ(entry.proof->checkpoint, "origin\n9\nroot\n");
}

TEST(SigstoreBundleTest, NumbersMayBeTextOrNumbersAndZeroMayBeLeftOut) {
  const SigstoreBundleRead numbered =
      ReadSigstoreBundle(Edited(R"("logIndex":"7")", R"("logIndex":7)"));
  ASSERT_EQ(numbered.form, SigstoreForm::kMessageSignature) << numbered.problem;
  EXPECT_EQ(numbered.bundle.entries[0].log_index, 7);

  const SigstoreBundleRead omitted =
      ReadSigstoreBundle(Edited(R"("integratedTime":"1700000000",)", ""));
  ASSERT_EQ(omitted.form, SigstoreForm::kMessageSignature) << omitted.problem;
  EXPECT_EQ(omitted.bundle.entries[0].integrated_time, 0);

  for (const std::string_view number :
       {R"("-1")", "-1", R"("07")", R"("7.0")", "7.5", R"("")", "true",
        R"("9223372036854775808")"}) {
    const SigstoreBundleRead read = ReadSigstoreBundle(
        Edited(R"("logIndex":"7")",
               std::string(R"("logIndex":)") + std::string(number)));
    EXPECT_EQ(read.form, SigstoreForm::kMalformed) << number;
    EXPECT_FALSE(read.problem.empty());
  }
}

TEST(SigstoreBundleTest, TheOptionalEvidenceMayBeAbsent) {
  const SigstoreBundleRead promise = ReadSigstoreBundle(
      Edited(R"("inclusionPromise":{"signedEntryTimestamp":"BAUG"},)", ""));
  ASSERT_EQ(promise.form, SigstoreForm::kMessageSignature) << promise.problem;
  EXPECT_TRUE(promise.bundle.entries[0].signed_entry_timestamp.empty());

  const SigstoreBundleRead bare = ReadSigstoreBundle(
      Edited(R"(,"timestampVerificationData":{"rfc3161Timestamps":[)"
             R"({"signedTimestamp":"MAA="}]})",
             ""));
  ASSERT_EQ(bare.form, SigstoreForm::kMessageSignature) << bare.problem;
  EXPECT_TRUE(bare.bundle.timestamps.empty());

  const SigstoreBundleRead unlogged = ReadSigstoreBundle(Signature(""));
  ASSERT_EQ(unlogged.form, SigstoreForm::kMessageSignature) << unlogged.problem;
  EXPECT_TRUE(unlogged.bundle.entries.empty());
}

TEST(SigstoreBundleTest, AnotherFormIsUnknownRatherThanMalformed) {
  for (const std::string& text :
       {Edited("bundle.v0.3+json", "bundle.v0.4+json"),
        Edited("application/vnd.dev.sigstore.bundle.v0.3+json",
               "application/vnd.dev.sigstore.bundle+json;version=0.2"),
        Edited("\"messageSignature\"", "\"dsseEnvelope\""),
        Edited("\"certificate\"", "\"publicKey\""),
        Edited("\"certificate\"", "\"x509CertificateChain\"")}) {
    const SigstoreBundleRead read = ReadSigstoreBundle(text);
    EXPECT_EQ(read.form, SigstoreForm::kUnknown) << text;
    EXPECT_FALSE(read.problem.empty());
  }
}

TEST(SigstoreBundleTest, TheOlderSpellingOfTheMediaTypeIsRead) {
  const SigstoreBundleRead read = ReadSigstoreBundle(
      Edited("application/vnd.dev.sigstore.bundle.v0.3+json",
             "application/vnd.dev.sigstore.bundle+json;version=0.3"));
  EXPECT_EQ(read.form, SigstoreForm::kMessageSignature) << read.problem;
}

TEST(SigstoreBundleTest, TextThatIsNoBundleIsMalformed) {
  for (const std::string& text :
       {std::string(),
        std::string("{"),
        std::string("[]"),
        std::string("null"),
        std::string(R"({"mediaType":7})"),
        std::string(
            R"({"mediaType":"application/vnd.dev.sigstore.bundle.v0.3+json"})"),
        Edited("\"AQID\"", "\"A*ID\""),
        Edited("\"AQID\"", "\"\""),
        Edited("\"AQID\"", "7"),
        Edited("\"BwgJ\"", "\"\""),
        Edited("\"SHA2_256\"", "\"\""),
        Edited(R"("kind":"hashedrekord")", R"("kind":"")"),
        Edited(R"("rootHash":"AAAA)", R"("rootHash":"AA)"),
        Edited(R"("hashes":["AAAA)", R"("hashes":["AA)"),
        Edited(R"("hashes":[)", R"("hashes":7,"other":[)"),
        Edited(R"("checkpoint":{"envelope":"origin\n9\nroot\n"})",
               R"("checkpoint":{})"),
        Edited(R"("tlogEntries":[)", R"("tlogEntries":[7,)"),
        Edited(R"("inclusionProof":{)", R"("inclusionProof":7,"other":{)"),
        Edited(R"("rfc3161Timestamps":[)", R"("rfc3161Timestamps":[{},)"),
        Edited(R"("canonicalizedBody":"e30=")", R"("canonicalizedBody":"")")}) {
    const SigstoreBundleRead read = ReadSigstoreBundle(text);
    EXPECT_EQ(read.form, SigstoreForm::kMalformed) << text;
    EXPECT_FALSE(read.problem.empty()) << text;
  }
}

TEST(SigstoreBundleTest, ABundleCarriesNoMoreThanItsLimits) {
  std::string entries = Entry();
  for (std::size_t count = 1; count < kMaxSigstoreLogEntries; ++count) {
    entries += "," + Entry();
  }
  const SigstoreBundleRead full = ReadSigstoreBundle(Signature(entries));
  ASSERT_EQ(full.form, SigstoreForm::kMessageSignature) << full.problem;
  EXPECT_EQ(full.bundle.entries.size(), kMaxSigstoreLogEntries);
  EXPECT_EQ(ReadSigstoreBundle(Signature(entries + "," + Entry())).form,
            SigstoreForm::kMalformed);

  std::string timestamps;
  for (std::size_t count = 0; count < kMaxSigstoreTimestamps; ++count) {
    timestamps += R"({"signedTimestamp":"MAA="},)";
  }
  EXPECT_EQ(ReadSigstoreBundle(Edited(R"("rfc3161Timestamps":[)",
                                      R"("rfc3161Timestamps":[)" + timestamps))
                .form,
            SigstoreForm::kMalformed);

  std::string hashes;
  for (std::size_t count = 0; count < kMaxSigstoreProofHashes; ++count) {
    hashes += "\"" + std::string(kHash) + "\",";
  }
  EXPECT_EQ(
      ReadSigstoreBundle(Edited(R"("hashes":[)", R"("hashes":[)" + hashes))
          .form,
      SigstoreForm::kMalformed);

  std::string padded = Signature();
  padded.append(kMaxSigstoreBundleBytes, ' ');
  EXPECT_EQ(ReadSigstoreBundle(padded).form, SigstoreForm::kMalformed);
}

TEST(SigstoreBundleTest, Base64IsReadWithEitherAlphabetAndAnyPadding) {
  EXPECT_EQ(DecodeBase64("AQID"), (ByteVector{1, 2, 3}));
  EXPECT_EQ(DecodeBase64("+/8="), (ByteVector{0xfb, 0xff}));
  EXPECT_EQ(DecodeBase64("-_8"), (ByteVector{0xfb, 0xff}));
  EXPECT_EQ(DecodeBase64("+/8"), (ByteVector{0xfb, 0xff}));
  EXPECT_EQ(DecodeBase64(""), ByteVector{});
  EXPECT_EQ(DecodeBase64("A Q I D"), std::nullopt);
  EXPECT_EQ(DecodeBase64("AQ\nID"), std::nullopt);
  EXPECT_EQ(DecodeBase64("A=QID"), std::nullopt);
  EXPECT_EQ(DecodeBase64("A"), std::nullopt);
}

}
}
