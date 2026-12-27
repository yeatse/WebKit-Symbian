/*
 * Copyright (C) 2019 Sony Interactive Entertainment Inc.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "config.h"
#include "CertificateInfo.h"

#if USE(CURL) || USE(SYMBIAN_HTTP)

#include <wtf/CrossThreadCopier.h>

#if USE(SYMBIAN_HTTP)
// The system verifies certificates and keeps them to itself.
#elif USE(MBEDTLS)
#include "MbedTLSHelper.h"
#else
#include "OpenSSLHelper.h"
#include <openssl/ssl.h>
#endif

namespace WebCore {

CertificateInfo::CertificateInfo(int verificationError, CertificateChain&& certificateChain)
    : m_verificationError(verificationError)
    , m_certificateChain(WTF::move(certificateChain))
{
}

CertificateInfo CertificateInfo::isolatedCopy() const
{
    return { m_verificationError, crossThreadCopy(m_certificateChain) };
}

String CertificateInfo::verificationErrorDescription() const
{
#if USE(SYMBIAN_HTTP)
    return { };
#elif USE(MBEDTLS)
    return MbedTLS::verificationErrorDescription(m_verificationError);
#else
    return String::fromLatin1(X509_verify_cert_error_string(m_verificationError));
#endif
}

CertificateInfo::Certificate CertificateInfo::makeCertificate(std::span<const uint8_t> buffer)
{
    Certificate certificate;
    certificate.append(buffer);
    return certificate;
}

std::optional<CertificateSummary> CertificateInfo::summary() const
{
    if (!m_certificateChain.size())
        return std::nullopt;

#if USE(SYMBIAN_HTTP)
    return std::nullopt;
#elif USE(MBEDTLS)
    return MbedTLS::createSummaryInfo(m_certificateChain.at(0));
#else
    return OpenSSL::createSummaryInfo(m_certificateChain.at(0));
#endif
}

}

#endif
