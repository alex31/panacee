// SPDX-License-Identifier: GPL-3.0-or-later
#include "checksession.h"
#include <QTimer>
#include <algorithm>

namespace {
constexpr qsizetype kCheckChunk = 300;      // petit : résultats rapides et parallèles
constexpr qsizetype kRewriteChunk = 12'000; // grand : la reformulation doit rester cohérente
constexpr qsizetype kContext = 600;
constexpr int kParallel = 12;
}

void CheckSession::begin(std::shared_ptr<Provider> provider, QList<TextEdit::Chunk> chunks)
{
    cancel();
    m_provider = std::move(provider);
    m_chunks = std::move(chunks);
    m_rewritten = QStringList(m_chunks.size(), QString());
    m_failure.clear();
    m_usage = {};
    m_next = m_done = 0;
    emit progress(0, int(m_chunks.size()));
    for (int i = 0; i < kParallel; ++i)
        launchNext();
}

void CheckSession::check(std::shared_ptr<Provider> provider, const QString &text)
{
    m_text = text;
    m_directive.clear();
    const auto chunks = provider->checkChunks(text, kCheckChunk);
    begin(std::move(provider), chunks);
}

void CheckSession::rewrite(std::shared_ptr<Provider> provider, const QString &text,
                           const QString &directive)
{
    m_text = text;
    m_directive = directive;
    begin(std::move(provider), TextEdit::split(text, kRewriteChunk));
}

void CheckSession::cancel()
{
    ++m_generation;
    // On peut être appelé depuis un retour du moteur : il ne doit pas mourir dessous.
    if (m_provider)
        QTimer::singleShot(0, this, [keep = std::move(m_provider)] {});
    m_provider.reset();
}

void CheckSession::launchNext()
{
    if (!m_provider || m_next >= m_chunks.size() || !m_failure.isEmpty())
        return;
    const int index = m_next++;
    const TextEdit::Chunk &chunk = m_chunks[index];
    const quint64 generation = m_generation;

    // Les blancs de bord ne sont pas envoyés : le modèle ne les rendrait pas fidèlement.
    const QString core = chunk.text.trimmed();
    if (core.isEmpty()) {
        m_rewritten[index] = chunk.text;
        QTimer::singleShot(0, this, [this, generation] {
            if (generation == m_generation)
                chunkEnded({}, {});
        });
        return;
    }
    if (!m_directive.isEmpty()) {
        const qsizetype lead = chunk.text.indexOf(core);
        const QString before = chunk.text.left(lead), after = chunk.text.mid(lead + core.size());
        m_provider->rewrite(core, m_directive, [=, this](const RewriteResult &r) {
            if (generation != m_generation)
                return;
            m_rewritten[index] = before + r.text.trimmed() + after;
            chunkEnded(r.usage, r.failure);
        });
        return;
    }
    const qsizetype from = std::max<qsizetype>(0, chunk.start - kContext);
    m_provider->check(chunk.text, m_text.mid(from, chunk.start - from),
                      [=, this](const CheckResult &r) {
        if (generation != m_generation)
            return;
        if (r.ok())
            emit chunkChecked(index, r);
        if (generation == m_generation)
            chunkEnded(r.usage, r.failure);
    });
}

void CheckSession::chunkEnded(const Usage &usage, const QString &failure)
{
    m_usage += usage;
    ++m_done;
    if (m_failure.isEmpty())
        m_failure = failure;
    // Après un échec, on attend seulement les requêtes déjà parties.
    const int expected = m_failure.isEmpty() ? int(m_chunks.size()) : m_next;
    if (m_done < expected) {
        emit progress(m_done, int(m_chunks.size()));
        launchNext();
        return;
    }
    const double cost = m_provider->cost(m_usage);
    const QString result = m_failure;
    const bool isRewrite = !m_directive.isEmpty();
    cancel();
    if (isRewrite && result.isEmpty())
        emit rewritten(m_rewritten.join(QString()));
    emit finished(result, cost);
}
