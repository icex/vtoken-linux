// SPDX-License-Identifier: GPL-3.0-or-later
#include "looks.h"

#include "logging.h"

#include <QCryptographicHash>
#include <QImage>
#include <QPainter>
#include <QVariant>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <future>
#include <thread>
#include <utility>
#include <vector>

#include <poppler-form.h>

namespace vtoken::sign {

namespace {

using namespace Qt::StringLiterals;
using Clock = std::chrono::steady_clock;

/// What Poppler complains about although it draws everything. More may follow,
/// but it can come from the document.
constexpr const char *HarmlessComplaints[] = {
    "Invalid Font Weight",                               // would only help to choose a substitute
    "Mismatch between font type and embedded font file", // it goes by the file
    "Could not parse ligature component",                // is for copying text
    "Non conformant codestream TPsot==TNsot",            // a common mistake that can be put right
    "Can't get Fields array",                            // fields are drawn all the same
    "Missing or empty DescendantFonts entry",            // if the font is used, there is another complaint
};

bool isHarmless(const QString &complaint)
{
    // "Error (1234): " comes first, with the place in the document.
    const QString text = complaint.mid(complaint.indexOf(u": "_s) + 2);
    return std::ranges::any_of(HarmlessComplaints,
                               [&](const char *harmless) { return text.startsWith(QLatin1String(harmless)); });
}

/// Large enough for the smallest detail to leave a trace.
QSize sizeOfPicture(const QSizeF &page)
{
    constexpr double FewestPixels = 1e6;
    constexpr double MostPixels = 4e6;
    constexpr double LongestSide = 30'000;
    const double area = page.width() * page.height();
    const double scale = std::min(std::sqrt(std::clamp(area, FewestPixels, MostPixels) / area),
                                  LongestSide / std::max(page.width(), page.height()));
    return (page * scale).toSize().expandedTo({1, 1});
}

/// The pages of one document, for all threads that draw them.
class Drawing
{
public:
    Drawing(const QByteArray &pdf, const QByteArray &password, const std::optional<SignaturePlace> &signature,
            std::chrono::milliseconds limit, const std::stop_token &stop)
        : m_pdf(pdf), m_password(password), m_signature(signature), m_stop(stop), m_end(Clock::now() + limit)
    {
    }

    std::optional<Looks> run()
    {
        const auto document = openPdf(m_pdf, m_password);
        if (!document || document->isLocked())
            return {};
        m_pages.resize(size_t(document->numPages()));
        std::vector<std::future<void>> helpers;
        for (size_t count = 1; count < threads(); ++count) {
            helpers.push_back(std::async([this] {
                if (const auto own = openPdf(m_pdf, m_password))
                    drawPages(*own);
            }));
        }
        drawPages(*document);
        for (std::future<void> &helper : helpers)
            helper.get();
        if (isOver())
            return {};

        Looks looks;
        for (const DrawnPage &page : m_pages) {
            if (page.isIncomplete && !looks.incompletePage)
                looks.incompletePage = int(looks.pages.size());
            looks.pages.append(page.look);
        }
        return looks;
    }

    QList<EmptyField> blankFields(const QList<EmptyField> &fields) const
    {
        const auto document = openPdf(m_pdf, m_password);
        std::unique_ptr<Poppler::Page> page;
        QImage picture;
        QList<EmptyField> blank;
        for (const EmptyField &field : fields) {
            if (!page || page->index() != field.page) {
                page = document ? document->page(field.page) : nullptr;
                if (!page)
                    return {};
                picture = draw(*page);
            }
            hideSignature(*page, field.name);
            const QImage without = draw(*page);
            if (isOver())
                return {};
            if (std::exchange(picture, without) == without)
                blank.append(field);
        }
        return blank;
    }

private:
    struct DrawnPage {
        PageLook look;
        bool isIncomplete = false;
    };

    /// Of a page, those with this name.
    static void hideSignature(const Poppler::Page &page, const QString &name)
    {
        for (const auto &field : page.formFields()) {
            if (field->type() == Poppler::FormField::FormSignature && field->fullyQualifiedName() == name)
                field->setVisible(false);
        }
    }

    size_t threads() const
    {
        // Each may need a copy of the document.
        constexpr qsizetype MostMemory = 1024 * 1024 * 1024;
        constexpr size_t MostThreads = 8;
        return std::min({size_t(std::max(std::thread::hardware_concurrency(), 1u)), m_pages.size(), MostThreads,
                         size_t(MostMemory / (m_pdf.size() + 1) + 1)});
    }

    bool isOver() const { return m_stop.stop_requested() || Clock::now() > m_end; }

    void drawPages(Poppler::Document &document)
    {
        for (size_t index = m_next++; index < m_pages.size() && !isOver(); index = m_next++)
            m_pages[index] = drawPage(document, int(index));
    }

    DrawnPage drawPage(const Poppler::Document &document, int index) const
    {
        DrawnPage result;
        QImage picture;
        {
            const PopplerListener listener([&](const QString &complaint) {
                if (!result.isIncomplete && !isHarmless(complaint))
                    qCInfo(signLog, "Page %d cannot be drawn reliably", index + 1);
                result.isIncomplete |= !isHarmless(complaint);
            });
            const std::unique_ptr<Poppler::Page> page = document.page(index);
            if (!page || page->pageSizeF().isEmpty())
                return {{}, true};
            result.look.size = page->pageSizeF();
            picture = draw(*page);
        }

        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (m_signature && m_signature->page == index) {
            // The first picture shows that the signature stays in its place,
            // and the second one that nothing else has changed there.
            coverSignature(picture);
            const QImage below = drawWithoutSignature();
            hash.addData(QByteArrayView(below.constBits(), below.sizeInBytes()));
        }
        hash.addData(QByteArrayView(picture.constBits(), picture.sizeInBytes()));
        result.look.hash = hash.result();
        return result;
    }

    QImage draw(const Poppler::Page &page) const
    {
        constexpr double PointsPerInch = 72;
        const QSizeF size = page.pageSizeF();
        const QSize pixels = sizeOfPicture(size);
        const auto shouldAbort = [](const QVariant &drawing) {
            return static_cast<const Drawing *>(drawing.value<const void *>())->isOver();
        };
        return page.renderToImage(PointsPerInch * pixels.width() / size.width(),
                                  PointsPerInch * pixels.height() / size.height(), 0, 0, pixels.width(),
                                  pixels.height(), Poppler::Page::Rotate0, nullptr, nullptr, shouldAbort,
                                  QVariant::fromValue(static_cast<const void *>(this)));
    }

    QImage drawWithoutSignature() const
    {
        // Hiding a field changes the document, also for its other pages.
        const auto document = openPdf(m_pdf, m_password);
        const auto page = document ? document->page(m_signature->page) : nullptr;
        if (!page)
            return {};
        hideSignature(*page, m_signature->field);
        return draw(*page);
    }

    void coverSignature(QImage &picture) const
    {
        constexpr int Margin = 2; // for edges that are not sharp
        const QRectF &rect = m_signature->rect;
        const QRectF place(rect.x() * picture.width(), rect.y() * picture.height(), rect.width() * picture.width(),
                           rect.height() * picture.height());
        QPainter(&picture).fillRect(place.toAlignedRect().adjusted(-Margin, -Margin, Margin, Margin), Qt::white);
    }

    const QByteArray &m_pdf;
    const QByteArray &m_password;
    const std::optional<SignaturePlace> &m_signature;
    const std::stop_token &m_stop;
    const Clock::time_point m_end;
    std::vector<DrawnPage> m_pages;
    std::atomic<size_t> m_next = 0;
};

} // namespace

bool operator==(const PageLook &one, const PageLook &other)
{
    constexpr double Tolerance = 0.001;
    const QSizeF difference = one.size - other.size;
    return std::abs(difference.width()) < Tolerance && std::abs(difference.height()) < Tolerance
        && one.hash == other.hash;
}

std::optional<Looks> drawPages(const QByteArray &pdf, const QByteArray &password,
                               const std::optional<SignaturePlace> &signature, std::chrono::milliseconds limit,
                               const std::stop_token &stop)
{
    return Drawing(pdf, password, signature, limit, stop).run();
}

QList<EmptyField> blankFields(const QByteArray &pdf, const QByteArray &password, const QList<EmptyField> &fields,
                              std::chrono::milliseconds limit)
{
    return fields.isEmpty() ? fields : Drawing(pdf, password, {}, limit, {}).blankFields(fields);
}

} // namespace vtoken::sign
