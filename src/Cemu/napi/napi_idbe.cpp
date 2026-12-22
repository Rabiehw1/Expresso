#include "Common/precompiled.h"
#include "napi.h"
#include "napi_helper.h"

#include "curl/curl.h"
#include "pugixml.hpp"
#include "Cafe/IOSU/legacy/iosu_crypto.h"

#include "Cemu/ncrypto/ncrypto.h"
#include "Cemu/ncrypto/PlayerKeys.h"
#include "openssl/sha.h"
#include "util/crypto/aes128.h"
#include "util/helpers/StringHelpers.h"
#include "config/ActiveSettings.h"
#include "config/NetworkSettings.h"

namespace NAPI
{

	std::string IDBEIconDataV0::LanguageInfo::GetGameNameUTF8()
	{
		return StringHelpers::ToUtf8(gameName);
	}

	std::string IDBEIconDataV0::LanguageInfo::GetGameLongNameUTF8()
	{
		return StringHelpers::ToUtf8(gameLongName);
	}

	std::string IDBEIconDataV0::LanguageInfo::GetPublisherNameUTF8()
	{
		return StringHelpers::ToUtf8(publisherName);
	}

	void _decryptIDBEAndHash(IDBEIconDataV0* iconData, uint8* hash, uint8 keyIndex)
	{
		// the icon keys come from the player's console_keys.txt (zeros when missing)
		uint8 idbeAesKeys[4 * 16];
		uint8 idbeAesIv[16];
		for (int i = 0; i < 4; i++)
			PlayerKeys::Get(fmt::format("idbe_key_{}", i), idbeAesKeys + 16 * i, 16);
		PlayerKeys::Get("idbe_iv", idbeAesIv, 16);

		const uint8* aesKey = idbeAesKeys + 16 * keyIndex;

		uint8 iv[16];
		memcpy(iv, hash + 16, sizeof(iv));
		AES128_CBC_decrypt(hash, hash, 32, aesKey, idbeAesIv);
		AES128_CBC_decrypt((uint8*)iconData, (uint8*)iconData, sizeof(IDBEIconDataV0), aesKey, iv);
	}

	std::vector<uint8> IDBE_RequestRawEncrypted(NetworkService networkService, uint64 titleId)
	{
		CurlRequestHelper req;
		std::string requestUrl;
		switch (networkService)
		{
		case NetworkService::Pretendo:
			requestUrl = PretendoURLs::IDBEURL;
			break;
		case NetworkService::Custom:
			requestUrl = GetNetworkConfig().urls.IDBE.GetValue();
			break;
		case NetworkService::Nintendo:
		default:
			requestUrl = NintendoURLs::IDBEURL;
			break;
		}
		requestUrl.append(fmt::format(fmt::runtime("/{0:02X}/{1:016X}.idbe"), (uint32)((titleId >> 8) & 0xFF), titleId));
		req.initate(networkService, requestUrl, CurlRequestHelper::SERVER_SSL_CONTEXT::IDBE);

		if (!req.submitRequest(false))
		{
			cemuLog_log(LogType::Force, fmt::format("Failed to request IDBE icon for title {0:016X}", titleId));
			return {};
		}
		/*
			format:
			+0x00	uint8		version (0)
			+0x01	uint8		keyIndex
			+0x02	uint8[32]	hashSHA256
			+0x22	uint8[]		EncryptedIconData
		*/
		auto& receivedData = req.getReceivedData();
		return receivedData;
	}

	std::optional<IDBEIconDataV0> IDBE_Request(NetworkService networkService, uint64 titleId)
	{
		if (titleId == 0x000500301001500A ||
			titleId == 0x000500301001510A ||
			titleId == 0x000500301001520A)
		{
			// friend list has no icon, just fail immediately
			cemuLog_logDebug(LogType::Force, "Requesting IDBE for Friend List. Return none instead");
			return std::nullopt;
		}

		std::vector<uint8> idbeData = IDBE_RequestRawEncrypted(networkService, titleId);
		if (idbeData.size() < 0x22)
			return std::nullopt;
		if (idbeData[0] != 0)
		{
			cemuLog_log(LogType::Force, "IDBE_Request: File has invalid version");
			return std::nullopt;
		}
		uint8 keyIndex = idbeData[1];
		if (keyIndex >= 4)
		{
			cemuLog_log(LogType::Force, "IDBE_Request: Key index out of range");
			return std::nullopt;
		}
		if (idbeData.size() < (0x22 + sizeof(IDBEIconDataV0)))
		{
			cemuLog_log(LogType::Force, "IDBE_Request: File size does not match");
			return std::nullopt;
		}
		// extract hash and encrypted icon data
		uint8 hash[32];
		std::memcpy(hash, idbeData.data() + 0x2, 32);
		IDBEIconDataV0 iconDataV0;
		std::memcpy(&iconDataV0, idbeData.data() + 0x22, sizeof(IDBEIconDataV0));
		// decrypt icon data and hash
		_decryptIDBEAndHash(&iconDataV0, hash, keyIndex);
		// verify hash of decrypted data
		uint8 calcHash[SHA256_DIGEST_LENGTH];
		SHA256((const unsigned char*) &iconDataV0, sizeof(IDBEIconDataV0), calcHash);
		if (std::memcmp(calcHash, hash, SHA256_DIGEST_LENGTH) != 0)
		{
			cemuLog_log(LogType::Force, "IDBE_Request: Hash mismatch");
			return std::nullopt;
		}
		return std::optional(iconDataV0);
	}
};
