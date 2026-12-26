// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "rules.h"
#include <memory>

namespace Moteur {

// Les données de l'anglais et du français sont chargées indépendamment.
class English {
public:
    static std::shared_ptr<const English> instance();
    static std::shared_ptr<const English> load(const QString &directory);
    std::vector<Finding> check(const QString &text) const;
    const Lexicon &lexicon() const { return m_lexicon; }
    const Parser &parser() const { return m_parser; }

private:
    English() = default;
    Lexicon m_lexicon;
    Parser m_parser{m_lexicon, Lang::English};
    Rules m_rules{m_lexicon, m_parser, Lang::English};
};

} // namespace Moteur
