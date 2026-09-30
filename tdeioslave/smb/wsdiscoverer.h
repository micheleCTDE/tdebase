/////////////////////////////////////////////////////////////////////////////
//
// Project:     SMB tdeioslave for TDE
//
// File:        wsdiscoverer.h
//
// Abstract:    WS-Discovery support for SMB host browsing
//
// Author(s):   Sebastião Guerra
//
//---------------------------------------------------------------------------
//
// Copyright (c) 2026  Sebastião Guerra
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of the GNU General Public License as published by the
// Free Software Foundation; either version 2.1 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU Lesser General Public License for more details.
//
//     You should have received a copy of the GNU General Public License
//     along with this program; see the file COPYING.  If not, please obtain
//     a copy from http://www.gnu.org/copyleft/gpl.html
//
/////////////////////////////////////////////////////////////////////////////

/*
 * This implementation is private to the SMB ioslave and intentionally
 * supports only the IPv4 Probe/Resolve subset needed for SMB root browsing.
 */

#ifndef TDEIO_SMB_WSDISCOVERER_H
#define TDEIO_SMB_WSDISCOVERER_H

#include <tqobject.h>
#include <tqstring.h>
#include <tqvaluelist.h>
#include <netinet/in.h>

class TQSocketNotifier;
class TQTimer;

struct WSDCandidate
{
    TQString address;
    TQString displayName;
    TQString endpoint;
};

class WSDDiscoverer : public TQObject
{
    TQ_OBJECT

public:
    explicit WSDDiscoverer(TQObject *parent = 0);
    virtual ~WSDDiscoverer();

    bool start();
    void stop();
    bool isFinished() const { return m_finished; }
    const TQValueList<WSDCandidate>& candidates() const { return m_candidates; }

signals:
    void finished();

private slots:
    void socketActivated(int socket);
    void probeTimeout();
    void probeRetry();
    void resolveTimeout();
    void hardTimeout();

private:
    struct PendingEndpoint;
    void sendProbe();
    void sendResolveRequests();
    void processCandidates();
    void finish();
    void addProbeMatches(const TQByteArray& data, struct in_addr source);
    void acceptResolveMatches(const TQByteArray& data, struct in_addr source);

    int m_socket;
    TQSocketNotifier *m_notifier;
    TQTimer *m_probeTimer;
    TQTimer *m_probeRetryTimer;
    TQTimer *m_resolveTimer;
    TQTimer *m_hardTimer;
    bool m_finished;
    bool m_probeComplete;
    unsigned int m_probeRetries;
    int m_probeRetryDelay;
    unsigned int m_datagrams;
    TQString m_probeId;
    TQValueList<PendingEndpoint> *m_endpoints;
    TQValueList<WSDCandidate> m_candidates;
};

#endif
