// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) The AudiForm2QT contributors.
#include "fx/FxModel.h"

#include <algorithm>
#include <cmath>

#include "Session.h"

namespace {
QString qs(const rust::String &s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }
} // namespace

FxModel::FxModel(const QString &id, QObject *parent) : QObject(parent), m_id(id) {
    const QByteArray b = id.toUtf8();
    for (const af2::FxControl &c : af2::fx_controls(rust::Str(b.constData(), static_cast<size_t>(b.size())))) {
        FxCtl k;
        k.key = qs(c.key);
        k.name = qs(c.name);
        k.unit = qs(c.unit);
        k.group = qs(c.group);
        k.min = c.min;
        k.max = c.max;
        k.def = c.default_value;
        k.log = c.log && c.min > 0;
        k.toggle = c.toggle;
        k.hidden = c.hidden;
        for (const rust::String &ch : c.choices)
            k.choices << qs(ch);
        m_ctls << k;
        m_vals << c.default_value;
    }
}

int FxModel::k(const QString &key) const {
    for (int i = 0; i < m_ctls.size(); ++i)
        if (m_ctls[i].key == key)
            return i;
    for (int i = 0; i < m_ctls.size(); ++i)
        if (m_ctls[i].name == key)
            return i;
    return -1;
}

const FxCtl *FxModel::ctl(const QString &key) const {
    const int i = k(key);
    return i >= 0 ? &m_ctls[i] : nullptr;
}

double FxModel::get(const QString &key) const {
    const int i = k(key);
    return i >= 0 ? m_vals[i] : 0.0;
}

void FxModel::setAt(int k, double v, bool final) {
    if (k < 0 || k >= m_ctls.size())
        return;
    const FxCtl &c = m_ctls[k];
    const float x = static_cast<float>(std::clamp(v, std::min(c.min, c.max), std::max(c.min, c.max)));
    if (m_vals[k] == x) {
        if (final)
            Q_EMIT edited(k, true); // ends a gesture that got here live
        return;
    }
    m_vals[k] = x;
    Q_EMIT edited(k, final);
}

void FxModel::setAll(const QList<float> &vals) {
    for (int i = 0; i < m_vals.size() && i < vals.size(); ++i)
        m_vals[i] = vals[i];
    Q_EMIT edited(-1, true);
}

void FxModel::setLevels(float in, float out) {
    m_in = in;
    m_out = out;
    m_hasLevels = true;
    Q_EMIT levelsChanged();
}

double FxModel::db(float v) { return v <= 1e-5f ? -90.0 : 20.0 * std::log10(double(v)); }

void FxModel::setData(const QString &data) {
    if (data == m_data)
        return;
    m_data = data;
    Q_EMIT dataChanged();
}

void FxModel::setLoadError(const QString &e) {
    m_loadError = e;
    Q_EMIT dataChanged();
}

QList<float> FxModel::valuesFor(const QString &id, const QList<QPair<QString, double>> &carry) {
    FxModel m(id);
    QList<float> v = m.values();
    for (const auto &[key, value] : carry) {
        const int k = m.k(key);
        if (k >= 0) {
            const FxCtl &c = m.ctls()[k];
            v[k] = static_cast<float>(std::clamp(value, std::min(c.min, c.max), std::max(c.min, c.max)));
        }
    }
    return v;
}
