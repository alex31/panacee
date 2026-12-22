// SPDX-License-Identifier: GPL-3.0-or-later
#include "conjugator.h"
#include "elision.h"
#include "engine.h"
#include <QFile>
#include <QHash>
#include <QSet>
#include <algorithm>
#include <bit>

using namespace Qt::StringLiterals;
using namespace Moteur;

namespace Dico {

namespace {

// Se conjuguent avec être, mais avec avoir s'ils ont un complément d'objet
// (« j'ai monté l'escalier ») ; le lexique ne le précise pas toujours.
const QSet<QString> kBothAuxiliaries = {
    u"monter"_s, u"remonter"_s, u"descendre"_s, u"redescendre"_s, u"sortir"_s, u"ressortir"_s, u"entrer"_s, u"rentrer"_s,
    u"retourner"_s, u"passer"_s, u"repasser"_s, u"accourir"_s, u"apparaître"_s, u"apparaitre"_s, u"demeurer"_s, u"éclore"_s};

// « Se » y est complément indirect : « elles se sont parlé ».
const QSet<QString> kIndirectReflexive = {
    u"parler"_s, u"téléphoner"_s, u"permettre"_s, u"promettre"_s, u"demander"_s, u"dire"_s, u"imaginer"_s,
    u"rappeler"_s, u"procurer"_s, u"jurer"_s, u"figurer"_s, u"arroger"_s};

QString join(const QStringList &forms) { return forms.join(u" / "_s); }

} // namespace

const Tense *Conjugation::tense(const QString &mood, const QString &name) const
{
    for (const Mood &m : moods)
        if (m.name == mood)
            for (const Tense &t : m.tenses)
                if (t.name == name)
                    return &t;
    return nullptr;
}

std::shared_ptr<const Conjugator> Conjugator::instance()
{
    struct Owner {
        Lexicon lexicon;
        Conjugator conjugator{lexicon};
    };
    static const std::shared_ptr<const Conjugator> shared = []() -> std::shared_ptr<const Conjugator> {
        QFile f(Engine::dataDirectory() + u"/lexique.bin"_s);
        const auto owner = std::make_shared<Owner>();
        if (!f.open(QIODevice::ReadOnly) || !owner->lexicon.load(qUncompress(f.readAll())))
            return nullptr;
        return {owner, &owner->conjugator};
    }();
    return shared;
}

QStringList Conjugator::infinitives(const QString &form) const
{
    QStringList out;
    const int id = m_lexicon.find(form.toLower().replace(QChar(0x2019), u'\'').toStdString());
    if (id >= 0)
        for (const Analysis *a = m_lexicon.begin(id); a != m_lexicon.end(id); ++a)
            if (const QString lemma = QString::fromUtf8(m_lexicon.lemma(a->lemma).data()); a->pos == Verb && !out.contains(lemma))
                out << lemma;
    return out;
}

struct Conjugator::Forms {
    uint8_t valence = 0;
    uint8_t persons = 0; // celles qui existent à un temps au moins
    QString infinitive, present; // participe présent
    std::array<std::array<QStringList, 6>, 11> finite; // rang du bit de mode, puis personne
    std::array<QString, 4> past; // masculin, féminin, puis pluriels

    const QStringList &of(Mode mode, int person) const { return finite[size_t(std::countr_zero(unsigned(mode)))][size_t(person)]; }
    QString participle(bool feminine, bool plural) const
    {
        const QString &exact = past[size_t(feminine) + 2 * size_t(plural)];
        return exact.isEmpty() ? past[0] : exact; // « elles se sont succédé »
    }
};

Conjugator::Forms Conjugator::forms(const QString &infinitive) const
{
    Forms out;
    const std::string key = infinitive.toLower().replace(QChar(0x2019), u'\'').toStdString();
    const int id = m_lexicon.find(key);
    if (id < 0)
        return out;
    uint32_t lemma = 0;
    for (const Analysis *a = m_lexicon.begin(id); a != m_lexicon.end(id); ++a)
        if (a->pos == Verb && (a->modes & Inf) && m_lexicon.lemma(a->lemma) == key)
            lemma = a->lemma, out.valence |= a->valence;
    if (!lemma)
        return out;
    out.infinitive = infinitive.toLower();
    struct Variant { int form, frequency; };
    std::vector<Variant> list;
    const auto [first, last] = m_lexicon.lemmaForms(lemma);
    for (const int *f = first; f != last; ++f)
        list.push_back({*f, m_lexicon.form(*f).frequency});
    std::stable_sort(list.begin(), list.end(), [](const Variant &a, const Variant &b) { return a.frequency > b.frequency; });
    const auto add = [](QStringList &to, const QString &w) {
        if (!to.contains(w))
            to << w;
    };
    for (const Variant &v : list) {
        const QString text = QString::fromUtf8(m_lexicon.text(v.form).data());
        for (const Analysis *a = m_lexicon.begin(v.form); a != m_lexicon.end(v.form); ++a) {
            if (a->pos != Verb || a->lemma != lemma)
                continue;
            for (int mode = std::countr_zero(unsigned(Pres)); mode <= std::countr_zero(unsigned(Imper)); ++mode)
                if (a->modes & (1 << mode))
                    for (int p = 0; p < 6; ++p)
                        if (a->persons & (1 << p)) {
                            add(out.finite[size_t(mode)][size_t(p)], text);
                            if (mode < std::countr_zero(unsigned(Imper))) // « pleuvez ! » ne fait pas « vous pleuvez »
                                out.persons |= uint8_t(1 << p);
                        }
            if ((a->modes & PresPart) && out.present.isEmpty())
                out.present = text;
            if (a->modes & PastPart)
                for (int i = 0; i < 4; ++i)
                    if ((a->gn & (i & 1 ? Fem : Masc)) && (a->gn & (i & 2 ? Plur : Sing)) && out.past[size_t(i)].isEmpty())
                        out.past[size_t(i)] = text;
        }
    }
    return out;
}

bool Conjugator::knows(const QString &infinitive) const { return !forms(infinitive).infinitive.isEmpty(); }

QList<Voice> Conjugator::voices(const QString &infinitive) const
{
    const Forms f = forms(infinitive);
    if (f.infinitive.isEmpty())
        return {};
    if (f.valence & OnlyPronominal)
        return {Voice::Pronominal};
    QList<Voice> out = {Voice::Active};
    if (kBothAuxiliaries.contains(f.infinitive))
        out << Voice::WithAvoir;
    if (f.valence & Pronominal)
        out << Voice::Pronominal;
    if ((f.valence & Transitive) && !(f.valence & WithEtre) && !f.past[1].isEmpty() && f.infinitive != u"avoir")
        out << Voice::Passive;
    return out;
}

Conjugation Conjugator::conjugate(const QString &infinitive, Voice voice, bool feminine) const
{
    Conjugation out;
    const Forms f = forms(infinitive);
    if (f.infinitive.isEmpty())
        return out;
    const bool reflexive = voice == Voice::Pronominal, passive = voice == Voice::Passive;
    const bool withEtre = reflexive || (voice == Voice::Active && ((f.valence & WithEtre) || kBothAuxiliaries.contains(f.infinitive)));
    const Forms etre = forms(u"être"_s), avoir = forms(u"avoir"_s);
    const Forms &simple = passive ? etre : f;
    const Forms &auxiliary = withEtre ? etre : avoir;
    const bool agrees = passive || (withEtre && !(reflexive && kIndirectReflexive.contains(f.infinitive)));
    const bool vowel = elides(f.infinitive);

    out.auxiliary = withEtre ? u"être"_s : u"avoir"_s;
    out.infinitive = reflexive ? (vowel ? u"s'"_s : u"se "_s) + f.infinitive : f.infinitive;
    if (f.infinitive.endsWith(u"er") && f.infinitive != u"aller")
        out.group = u"1er groupe"_s;
    else if (f.infinitive.endsWith(u"ir") || f.infinitive.endsWith(u"ïr"))
        out.group = f.present.endsWith(u"issant") || f.present.endsWith(u"ïssant") ? u"2e groupe"_s : u"3e groupe"_s;
    else
        out.group = f.infinitive == u"être" || f.infinitive == u"avoir" ? u"auxiliaire"_s : u"3e groupe"_s;
    if (kBothAuxiliaries.contains(f.infinitive) && !reflexive && !passive)
        out.note = f.infinitive == u"accourir" || f.infinitive == u"apparaître" || f.infinitive == u"apparaitre" || f.infinitive == u"éclore"
            ? u"Se conjugue avec être ou avec avoir."_s
            : f.infinitive == u"demeurer" ? u"Avec être au sens de « rester », avec avoir au sens d'« habiter »."_s
                                          : u"Avec être en général, avec avoir s'il y a un complément d'objet direct."_s;
    else if (reflexive && kIndirectReflexive.contains(f.infinitive))
        out.note = u"Le participe reste invariable quand « se » est complément indirect."_s;

    // Verbes impersonnels : « il pleut », jamais « elle pleut ».
    const uint8_t persons = f.persons;
    const bool impersonal = persons == 4;
    const auto participle = [&](bool plural) { return f.participle(agrees && feminine && !impersonal, agrees && plural); };
    const bool hasPast = !f.past[0].isEmpty();

    // Pronom sujet, pronom réfléchi et « que », élidés devant la forme.
    const auto subject = [&](int person, const QString &next, bool que) {
        static const QString me[] = {u"me"_s, u"te"_s, u"se"_s, u"nous"_s, u"vous"_s, u"se"_s};
        QString s;
        const bool start = !next.isEmpty() && elides(next) && !(next[0] == u'h' && !vowel);
        if (reflexive)
            s = start && person != 3 && person != 4 ? me[person].left(1) + u'\'' : me[person] + u' ';
        switch (person) {
        case 0: s.prepend(!reflexive && start ? u"j'"_s : u"je "_s); break;
        case 1: s.prepend(u"tu "_s); break;
        case 2: s.prepend(feminine && !impersonal ? u"elle "_s : u"il "_s); break;
        case 3: s.prepend(u"nous "_s); break;
        case 4: s.prepend(u"vous "_s); break;
        case 5: s.prepend(feminine ? u"elles "_s : u"ils "_s); break;
        }
        if (que)
            s.prepend(person == 2 || person == 5 ? u"qu'"_s : u"que "_s);
        return s;
    };
    const auto simpleTense = [&](const QString &name, Mode mode, bool que = false) {
        Tense t{name, {}, false};
        for (int p = 0; p < 6; ++p) {
            QStringList verb = persons & (1 << p) ? simple.of(mode, p) : QStringList();
            if (passive)
                for (QString &v : verb)
                    v += u' ' + participle(p > 2);
            t.cells << (verb.isEmpty() ? Cell{subject(p, {}, que), {}} : Cell{subject(p, verb.first(), que), join(verb)});
        }
        return t;
    };
    const auto compoundTense = [&](const QString &name, Mode mode, bool que = false) {
        Tense t{name, {}, true};
        for (int p = 0; p < 6; ++p) {
            const QStringList aux = auxiliary.of(mode, p);
            if (!(persons & (1 << p)) || aux.isEmpty() || !hasPast) {
                t.cells << Cell{subject(p, {}, que), {}};
                continue;
            }
            // Le h aspiré ne joue pas : c'est l'auxiliaire qui suit le pronom.
            QString verb = aux.first() + u' ' + (passive ? u"été "_s : QString()) + participle(p > 2);
            t.cells << Cell{subject(p, aux.first(), que), verb};
        }
        return t;
    };
    const auto used = [](const Tense &t) { return std::any_of(t.cells.begin(), t.cells.end(), [](const Cell &c) { return !c.verb.isEmpty(); }); };
    const auto mood = [&](const QString &name, std::initializer_list<Tense> tenses) {
        Mood m{name, {}};
        for (const Tense &t : tenses)
            if (used(t))
                m.tenses << t;
        if (!m.tenses.isEmpty())
            out.moods << m;
    };

    mood(u"Indicatif"_s, {simpleTense(u"Présent"_s, Pres), compoundTense(u"Passé composé"_s, Pres), simpleTense(u"Imparfait"_s, Imperf),
                          compoundTense(u"Plus-que-parfait"_s, Imperf), simpleTense(u"Passé simple"_s, Past), compoundTense(u"Passé antérieur"_s, Past),
                          simpleTense(u"Futur simple"_s, Fut), compoundTense(u"Futur antérieur"_s, Fut)});
    mood(u"Conditionnel"_s, {simpleTense(u"Présent"_s, Cond), compoundTense(u"Passé"_s, Cond)});
    mood(u"Subjonctif"_s, {simpleTense(u"Présent"_s, SubjPres, true), compoundTense(u"Passé"_s, SubjPres, true),
                           simpleTense(u"Imparfait"_s, SubjImp, true), compoundTense(u"Plus-que-parfait"_s, SubjImp, true)});

    Tense order{u"Présent"_s, {}, false}, orderPast{u"Passé"_s, {}, true};
    for (int p : {1, 3, 4}) {
        QStringList verb = f.of(Imper, p).isEmpty() ? QStringList() : simple.of(Imper, p);
        static const QHash<int, QString> self = {{1, u"-toi"_s}, {3, u"-nous"_s}, {4, u"-vous"_s}};
        for (QString &v : verb)
            v += reflexive ? self[p] : passive ? u' ' + participle(p > 2) : QString();
        order.cells << Cell{{}, join(verb)};
        const QStringList aux = auxiliary.of(Imper, p);
        orderPast.cells << Cell{{}, reflexive || passive || verb.isEmpty() || aux.isEmpty() || !hasPast ? QString() : aux.first() + u' ' + participle(p > 2)};
    }
    mood(u"Impératif"_s, {order, orderPast});

    const QString se = reflexive ? (vowel ? u"s'"_s : u"se "_s) : QString(), seAux = reflexive ? u"s'"_s : QString();
    const QString been = passive ? u"été "_s : QString();
    const auto one = [](const QString &name, const QString &subject, const QString &verb, bool compound) {
        return Tense{name, {Cell{subject, verb}}, compound};
    };
    const QString past = participle(false), present = passive ? u"étant "_s + past : f.present;
    mood(u"Infinitif"_s, {one(u"Présent"_s, se, passive ? u"être "_s + past : f.infinitive, false),
                          one(u"Passé"_s, seAux, hasPast ? auxiliary.infinitive + u' ' + been + past : QString(), true)});
    // Accords du participe : aimé, aimée, aimés, aimées.
    Tense parts{u"Passé"_s, {}, false};
    QStringList seen;
    for (int i : {0, 1, 2, 3})
        if (const QString &w = f.past[size_t(i)]; !w.isEmpty() && !seen.contains(w)) {
            seen << w;
            parts.cells << Cell{{}, w};
        }
    mood(u"Participe"_s, {one(u"Présent"_s, se, present, false), parts,
                          one(u"Passé composé"_s, seAux, hasPast ? auxiliary.present + u' ' + been + past : QString(), true)});
    mood(u"Gérondif"_s, {one(u"Présent"_s, u"en "_s + se, present, false),
                         one(u"Passé"_s, u"en "_s + seAux, hasPast ? auxiliary.present + u' ' + been + past : QString(), true)});
    return out;
}

QStringList Conjugator::describe(const QString &form, const QString &lemma) const
{
    QStringList out;
    const int id = m_lexicon.find(form.toLower().replace(QChar(0x2019), u'\'').toStdString());
    if (id < 0)
        return out;
    const std::string base = lemma.toLower().toStdString();
    static const QString persons[] = {u"1re pers. du singulier"_s, u"2e pers. du singulier"_s, u"3e pers. du singulier"_s,
                                      u"1re pers. du pluriel"_s, u"2e pers. du pluriel"_s, u"3e pers. du pluriel"_s};
    static const QString modes[] = {u"infinitif"_s, u"participe présent"_s, u"participe passé"_s, u"indicatif présent"_s, u"imparfait"_s, u"passé simple"_s,
                                    u"futur"_s, u"conditionnel"_s, u"subjonctif présent"_s, u"subjonctif imparfait"_s, u"impératif"_s};
    for (const Analysis *a = m_lexicon.begin(id); a != m_lexicon.end(id); ++a) {
        if (m_lexicon.lemma(a->lemma) != base)
            continue;
        QString gender = (a->gn & (Masc | Fem)) == Masc ? u"masculin"_s : (a->gn & (Masc | Fem)) == Fem ? u"féminin"_s : QString();
        if (const int number = a->gn & (Sing | Plur); number == Plur)
            gender += gender.isEmpty() ? u"pluriel"_s : u" pluriel"_s;
        else if (number == Sing && !gender.isEmpty())
            gender += u" singulier"_s;
        if (a->pos != Verb) {
            if (!gender.isEmpty() && !out.contains(gender) && a->pos != Name)
                out << gender;
            continue;
        }
        for (int m = 0; m < 11; ++m) {
            if (!(a->modes & (1 << m)))
                continue;
            if (m < 3) {
                out << (m == 2 && !gender.isEmpty() ? modes[m] + u' ' + gender : modes[m]);
                continue;
            }
            QStringList who;
            for (int p = 0; p < 6; ++p)
                if (a->persons & (1 << p))
                    who << persons[p];
            if (who.size() == 2 && who[0].endsWith(u"singulier") && who[1].endsWith(u"singulier"))
                who = {who[0].left(who[0].indexOf(u' ')) + u" et "_s + who[1]};
            out << modes[m] + (who.isEmpty() ? QString() : u", "_s + who.join(u" ou "_s));
        }
    }
    out.removeDuplicates();
    return out;
}

} // namespace Dico
