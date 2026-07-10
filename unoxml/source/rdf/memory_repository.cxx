/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <vector>

#include <cppuhelper/implbase.hxx>
#include <cppuhelper/exc_hlp.hxx>
#include <cppuhelper/supportsservice.hxx>

#include <comphelper/sequence.hxx>
#include <rtl/ref.hxx>

#include <com/sun/star/beans/Pair.hpp>
#include <com/sun/star/container/ElementExistException.hpp>
#include <com/sun/star/container/NoSuchElementException.hpp>
#include <com/sun/star/container/XEnumeration.hpp>
#include <com/sun/star/datatransfer/UnsupportedFlavorException.hpp>
#include <com/sun/star/io/IOException.hpp>
#include <com/sun/star/io/XOutputStream.hpp>
#include <com/sun/star/lang/IllegalArgumentException.hpp>
#include <com/sun/star/lang/WrappedTargetRuntimeException.hpp>
#include <com/sun/star/lang/XInitialization.hpp>
#include <com/sun/star/lang/XServiceInfo.hpp>
#include <com/sun/star/rdf/BlankNode.hpp>
#include <com/sun/star/rdf/FileFormat.hpp>
#include <com/sun/star/rdf/QueryException.hpp>
#include <com/sun/star/rdf/RepositoryException.hpp>
#include <com/sun/star/rdf/Statement.hpp>
#include <com/sun/star/rdf/XBlankNode.hpp>
#include <com/sun/star/rdf/XDocumentRepository.hpp>
#include <com/sun/star/rdf/XMetadatable.hpp>
#include <com/sun/star/rdf/XNamedGraph.hpp>
#include <com/sun/star/rdf/XQuerySelectResult.hpp>
#include <com/sun/star/rdf/XResource.hpp>
#include <com/sun/star/rdf/XURI.hpp>
#include <com/sun/star/uno/XComponentContext.hpp>

namespace
{
namespace beans = css::beans;
namespace container = css::container;
namespace datatransfer = css::datatransfer;
namespace io = css::io;
namespace lang = css::lang;
namespace rdf = css::rdf;
namespace uno = css::uno;

constexpr OUString sRepositoryService = u"com.sun.star.rdf.Repository"_ustr;

OUString nodeKey(const uno::Reference<rdf::XNode>& xNode)
{
    return xNode.is() ? xNode->getStringValue() : OUString();
}

bool matches(const uno::Reference<rdf::XNode>& xPattern, const uno::Reference<rdf::XNode>& xValue)
{
    return !xPattern.is() || (xValue.is() && nodeKey(xPattern) == nodeKey(xValue));
}

class MemoryGraphResult final : public cppu::WeakImplHelper<container::XEnumeration>
{
public:
    explicit MemoryGraphResult(std::vector<rdf::Statement> aStatements)
        : m_aStatements(std::move(aStatements))
    {
    }

    sal_Bool SAL_CALL hasMoreElements() override { return m_nIndex < m_aStatements.size(); }

    uno::Any SAL_CALL nextElement() override
    {
        const std::size_t nIndex = m_nIndex++;
        if (nIndex >= m_aStatements.size())
        {
            m_nIndex = m_aStatements.size();
            throw container::NoSuchElementException();
        }
        return uno::Any(m_aStatements[nIndex]);
    }

private:
    std::vector<rdf::Statement> m_aStatements;
    std::atomic<std::size_t> m_nIndex = 0;
};

class EmptyQuerySelectResult final : public cppu::WeakImplHelper<rdf::XQuerySelectResult>
{
public:
    sal_Bool SAL_CALL hasMoreElements() override { return false; }

    uno::Any SAL_CALL nextElement() override { throw container::NoSuchElementException(); }

    uno::Sequence<OUString> SAL_CALL getBindingNames() override { return {}; }
};

class MemoryRepository;

class MemoryNamedGraph final : public cppu::WeakImplHelper<rdf::XNamedGraph>
{
public:
    MemoryNamedGraph(MemoryRepository& rRepository, uno::Reference<rdf::XURI> xName);

    OUString SAL_CALL getStringValue() override;
    OUString SAL_CALL getNamespace() override;
    OUString SAL_CALL getLocalName() override;
    uno::Reference<rdf::XURI> SAL_CALL getName() override;
    void SAL_CALL clear() override;
    void SAL_CALL addStatement(const uno::Reference<rdf::XResource>& xSubject,
                               const uno::Reference<rdf::XURI>& xPredicate,
                               const uno::Reference<rdf::XNode>& xObject) override;
    void SAL_CALL removeStatements(const uno::Reference<rdf::XResource>& xSubject,
                                   const uno::Reference<rdf::XURI>& xPredicate,
                                   const uno::Reference<rdf::XNode>& xObject) override;
    uno::Reference<container::XEnumeration> SAL_CALL
    getStatements(const uno::Reference<rdf::XResource>& xSubject,
                  const uno::Reference<rdf::XURI>& xPredicate,
                  const uno::Reference<rdf::XNode>& xObject) override;

private:
    MemoryRepository& m_rRepository;
    uno::Reference<rdf::XURI> m_xName;
};

class MemoryRepository final
    : public cppu::WeakImplHelper<lang::XServiceInfo, rdf::XDocumentRepository,
                                  lang::XInitialization>
{
public:
    explicit MemoryRepository(uno::Reference<uno::XComponentContext> xContext)
        : m_xContext(std::move(xContext))
    {
    }

    OUString SAL_CALL getImplementationName() override { return u"memory_Repository"_ustr; }

    sal_Bool SAL_CALL supportsService(const OUString& rServiceName) override
    {
        return cppu::supportsService(this, rServiceName);
    }

    uno::Sequence<OUString> SAL_CALL getSupportedServiceNames() override
    {
        return { sRepositoryService };
    }

    uno::Reference<rdf::XBlankNode> SAL_CALL createBlankNode() override
    {
        const OUString sNodeId = "soffice-lite-" + OUString::number(++m_nBlankNodeId);
        try
        {
            return rdf::BlankNode::create(m_xContext, sNodeId);
        }
        catch (const lang::IllegalArgumentException&)
        {
            css::uno::Any anyEx = cppu::getCaughtException();
            throw lang::WrappedTargetRuntimeException(
                u"MemoryRepository::createBlankNode: invalid generated blank node"_ustr, *this,
                anyEx);
        }
    }

    uno::Reference<rdf::XNamedGraph> SAL_CALL
    importGraph(sal_Int16 nFormat, const uno::Reference<io::XInputStream>& xInStream,
                const uno::Reference<rdf::XURI>& xGraphName,
                const uno::Reference<rdf::XURI>& xBaseURI) override
    {
        if (!xInStream.is())
            throw lang::IllegalArgumentException(
                u"MemoryRepository::importGraph: stream is null"_ustr, *this, 1);
        if (!xGraphName.is())
            throw lang::IllegalArgumentException(
                u"MemoryRepository::importGraph: graph name is null"_ustr, *this, 2);
        if (!xBaseURI.is())
            throw lang::IllegalArgumentException(
                u"MemoryRepository::importGraph: base URI is null"_ustr, *this, 3);
        if (nFormat != rdf::FileFormat::RDF_XML)
            throw datatransfer::UnsupportedFlavorException(
                u"MemoryRepository::importGraph: format is not supported in lite runtime"_ustr,
                *this);

        // Lite conversion keeps the graph identity but intentionally does not parse RDF/XML.
        return createGraph(xGraphName);
    }

    void SAL_CALL exportGraph(sal_Int16 nFormat, const uno::Reference<io::XOutputStream>& xOutStream,
                              const uno::Reference<rdf::XURI>& xGraphName,
                              const uno::Reference<rdf::XURI>& xBaseURI) override
    {
        if (!xOutStream.is())
            throw lang::IllegalArgumentException(
                u"MemoryRepository::exportGraph: stream is null"_ustr, *this, 1);
        if (!xGraphName.is())
            throw lang::IllegalArgumentException(
                u"MemoryRepository::exportGraph: graph name is null"_ustr, *this, 2);
        if (!xBaseURI.is())
            throw lang::IllegalArgumentException(
                u"MemoryRepository::exportGraph: base URI is null"_ustr, *this, 3);
        if (nFormat != rdf::FileFormat::RDF_XML)
            throw datatransfer::UnsupportedFlavorException(
                u"MemoryRepository::exportGraph: format is not supported in lite runtime"_ustr,
                *this);

        {
            std::scoped_lock aGuard(m_aMutex);
            if (m_aGraphs.find(xGraphName->getStringValue()) == m_aGraphs.end())
                throw container::NoSuchElementException(
                    u"MemoryRepository::exportGraph: graph does not exist"_ustr, *this);
        }

        static constexpr char aEmptyRdf[] =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\"/>\n";
        uno::Sequence<sal_Int8> aBytes(reinterpret_cast<const sal_Int8*>(aEmptyRdf),
                                       sizeof(aEmptyRdf) - 1);
        xOutStream->writeBytes(aBytes);
    }

    uno::Sequence<uno::Reference<rdf::XURI>> SAL_CALL getGraphNames() override
    {
        std::vector<uno::Reference<rdf::XURI>> aNames;
        std::scoped_lock aGuard(m_aMutex);
        aNames.reserve(m_aGraphs.size());
        for (const auto& rEntry : m_aGraphs)
            aNames.push_back(rEntry.second->getName());
        return comphelper::containerToSequence(aNames);
    }

    uno::Reference<rdf::XNamedGraph> SAL_CALL
    getGraph(const uno::Reference<rdf::XURI>& xGraphName) override
    {
        if (!xGraphName.is())
            throw lang::IllegalArgumentException(
                u"MemoryRepository::getGraph: graph name is null"_ustr, *this, 0);

        std::scoped_lock aGuard(m_aMutex);
        auto it = m_aGraphs.find(xGraphName->getStringValue());
        return it == m_aGraphs.end() ? nullptr : it->second;
    }

    uno::Reference<rdf::XNamedGraph> SAL_CALL
    createGraph(const uno::Reference<rdf::XURI>& xGraphName) override
    {
        if (!xGraphName.is())
            throw lang::IllegalArgumentException(
                u"MemoryRepository::createGraph: graph name is null"_ustr, *this, 0);

        std::scoped_lock aGuard(m_aMutex);
        const OUString sGraphName = xGraphName->getStringValue();
        if (m_aGraphs.find(sGraphName) != m_aGraphs.end())
            throw container::ElementExistException(
                u"MemoryRepository::createGraph: graph already exists"_ustr, *this);
        auto xGraph = rtl::Reference<MemoryNamedGraph>(new MemoryNamedGraph(*this, xGraphName));
        m_aGraphs.emplace(sGraphName, xGraph);
        return xGraph;
    }

    void SAL_CALL destroyGraph(const uno::Reference<rdf::XURI>& xGraphName) override
    {
        if (!xGraphName.is())
            throw lang::IllegalArgumentException(
                u"MemoryRepository::destroyGraph: graph name is null"_ustr, *this, 0);

        std::scoped_lock aGuard(m_aMutex);
        const auto nErased = m_aGraphs.erase(xGraphName->getStringValue());
        m_aStatements.erase(xGraphName->getStringValue());
        if (!nErased)
            throw container::NoSuchElementException(
                u"MemoryRepository::destroyGraph: graph does not exist"_ustr, *this);
    }

    uno::Reference<container::XEnumeration> SAL_CALL
    getStatements(const uno::Reference<rdf::XResource>& xSubject,
                  const uno::Reference<rdf::XURI>& xPredicate,
                  const uno::Reference<rdf::XNode>& xObject) override
    {
        std::vector<rdf::Statement> aResult;
        std::scoped_lock aGuard(m_aMutex);
        for (const auto& rGraph : m_aStatements)
            appendMatching(aResult, rGraph.second, xSubject, xPredicate, xObject);
        return new MemoryGraphResult(std::move(aResult));
    }

    uno::Reference<rdf::XQuerySelectResult> SAL_CALL querySelect(const OUString&) override
    {
        throw rdf::QueryException(
            u"MemoryRepository::querySelect: SPARQL is not supported in lite runtime"_ustr, *this);
    }

    uno::Reference<container::XEnumeration> SAL_CALL queryConstruct(const OUString&) override
    {
        throw rdf::QueryException(
            u"MemoryRepository::queryConstruct: SPARQL is not supported in lite runtime"_ustr,
            *this);
    }

    sal_Bool SAL_CALL queryAsk(const OUString&) override
    {
        throw rdf::QueryException(
            u"MemoryRepository::queryAsk: SPARQL is not supported in lite runtime"_ustr, *this);
    }

    void SAL_CALL setStatementRDFa(const uno::Reference<rdf::XResource>&,
                                   const uno::Sequence<uno::Reference<rdf::XURI>>&,
                                   const uno::Reference<rdf::XMetadatable>& xObject,
                                   const OUString&, const uno::Reference<rdf::XURI>&) override
    {
        if (!xObject.is())
            throw lang::IllegalArgumentException(
                u"MemoryRepository::setStatementRDFa: object is null"_ustr, *this, 2);
    }

    void SAL_CALL removeStatementRDFa(const uno::Reference<rdf::XMetadatable>& xElement) override
    {
        if (!xElement.is())
            throw lang::IllegalArgumentException(
                u"MemoryRepository::removeStatementRDFa: element is null"_ustr, *this, 0);
    }

    beans::Pair<uno::Sequence<rdf::Statement>, sal_Bool> SAL_CALL
    getStatementRDFa(const uno::Reference<rdf::XMetadatable>& xElement) override
    {
        if (!xElement.is())
            throw lang::IllegalArgumentException(
                u"MemoryRepository::getStatementRDFa: element is null"_ustr, *this, 0);
        return {};
    }

    uno::Reference<container::XEnumeration> SAL_CALL
    getStatementsRDFa(const uno::Reference<rdf::XResource>&,
                      const uno::Reference<rdf::XURI>&,
                      const uno::Reference<rdf::XNode>&) override
    {
        return new MemoryGraphResult({});
    }

    void SAL_CALL initialize(const uno::Sequence<uno::Any>&) override {}

    void clearGraph(const uno::Reference<rdf::XURI>& xName)
    {
        std::scoped_lock aGuard(m_aMutex);
        ensureGraphExists(xName);
        m_aStatements[xName->getStringValue()].clear();
    }

    void addStatement(const uno::Reference<rdf::XURI>& xName,
                      const uno::Reference<rdf::XResource>& xSubject,
                      const uno::Reference<rdf::XURI>& xPredicate,
                      const uno::Reference<rdf::XNode>& xObject)
    {
        if (!xSubject.is() || !xPredicate.is() || !xObject.is())
            throw lang::IllegalArgumentException(
                u"MemoryRepository::addStatement: statement node is null"_ustr, *this, 0);

        std::scoped_lock aGuard(m_aMutex);
        ensureGraphExists(xName);
        auto& rStatements = m_aStatements[xName->getStringValue()];
        rdf::Statement aStatement(xSubject, xPredicate, xObject, xName);
        const bool bExists = std::any_of(rStatements.begin(), rStatements.end(),
                                         [&](const rdf::Statement& rExisting) {
                                             return sameStatement(rExisting, aStatement);
                                         });
        if (!bExists)
            rStatements.push_back(std::move(aStatement));
    }

    void removeStatements(const uno::Reference<rdf::XURI>& xName,
                          const uno::Reference<rdf::XResource>& xSubject,
                          const uno::Reference<rdf::XURI>& xPredicate,
                          const uno::Reference<rdf::XNode>& xObject)
    {
        std::scoped_lock aGuard(m_aMutex);
        ensureGraphExists(xName);
        auto& rStatements = m_aStatements[xName->getStringValue()];
        std::erase_if(rStatements, [&](const rdf::Statement& rStatement) {
            return statementMatches(rStatement, xSubject, xPredicate, xObject);
        });
    }

    uno::Reference<container::XEnumeration>
    graphStatements(const uno::Reference<rdf::XURI>& xName,
                    const uno::Reference<rdf::XResource>& xSubject,
                    const uno::Reference<rdf::XURI>& xPredicate,
                    const uno::Reference<rdf::XNode>& xObject)
    {
        std::vector<rdf::Statement> aResult;
        std::scoped_lock aGuard(m_aMutex);
        ensureGraphExists(xName);
        appendMatching(aResult, m_aStatements[xName->getStringValue()], xSubject, xPredicate,
                       xObject);
        return new MemoryGraphResult(std::move(aResult));
    }

private:
    static bool sameStatement(const rdf::Statement& rLeft, const rdf::Statement& rRight)
    {
        return nodeKey(rLeft.Subject) == nodeKey(rRight.Subject)
               && nodeKey(rLeft.Predicate) == nodeKey(rRight.Predicate)
               && nodeKey(rLeft.Object) == nodeKey(rRight.Object)
               && nodeKey(rLeft.Graph) == nodeKey(rRight.Graph);
    }

    static bool statementMatches(const rdf::Statement& rStatement,
                                 const uno::Reference<rdf::XResource>& xSubject,
                                 const uno::Reference<rdf::XURI>& xPredicate,
                                 const uno::Reference<rdf::XNode>& xObject)
    {
        return matches(xSubject, rStatement.Subject) && matches(xPredicate, rStatement.Predicate)
               && matches(xObject, rStatement.Object);
    }

    static void appendMatching(std::vector<rdf::Statement>& rResult,
                               const std::vector<rdf::Statement>& rStatements,
                               const uno::Reference<rdf::XResource>& xSubject,
                               const uno::Reference<rdf::XURI>& xPredicate,
                               const uno::Reference<rdf::XNode>& xObject)
    {
        for (const auto& rStatement : rStatements)
        {
            if (statementMatches(rStatement, xSubject, xPredicate, xObject))
                rResult.push_back(rStatement);
        }
    }

    void ensureGraphExists(const uno::Reference<rdf::XURI>& xName)
    {
        if (!xName.is())
            throw lang::IllegalArgumentException(
                u"MemoryRepository::ensureGraphExists: graph name is null"_ustr, *this, 0);
        if (m_aGraphs.find(xName->getStringValue()) == m_aGraphs.end())
            throw container::NoSuchElementException(
                u"MemoryRepository::ensureGraphExists: graph does not exist"_ustr, *this);
    }

    uno::Reference<uno::XComponentContext> m_xContext;
    mutable std::mutex m_aMutex;
    std::map<OUString, rtl::Reference<MemoryNamedGraph>> m_aGraphs;
    std::map<OUString, std::vector<rdf::Statement>> m_aStatements;
    sal_Int64 m_nBlankNodeId = 0;
};

MemoryNamedGraph::MemoryNamedGraph(MemoryRepository& rRepository, uno::Reference<rdf::XURI> xName)
    : m_rRepository(rRepository)
    , m_xName(std::move(xName))
{
}

OUString SAL_CALL MemoryNamedGraph::getStringValue() { return m_xName->getStringValue(); }

OUString SAL_CALL MemoryNamedGraph::getNamespace() { return m_xName->getNamespace(); }

OUString SAL_CALL MemoryNamedGraph::getLocalName() { return m_xName->getLocalName(); }

uno::Reference<rdf::XURI> SAL_CALL MemoryNamedGraph::getName() { return m_xName; }

void SAL_CALL MemoryNamedGraph::clear() { m_rRepository.clearGraph(m_xName); }

void SAL_CALL MemoryNamedGraph::addStatement(const uno::Reference<rdf::XResource>& xSubject,
                                             const uno::Reference<rdf::XURI>& xPredicate,
                                             const uno::Reference<rdf::XNode>& xObject)
{
    m_rRepository.addStatement(m_xName, xSubject, xPredicate, xObject);
}

void SAL_CALL MemoryNamedGraph::removeStatements(const uno::Reference<rdf::XResource>& xSubject,
                                                 const uno::Reference<rdf::XURI>& xPredicate,
                                                 const uno::Reference<rdf::XNode>& xObject)
{
    m_rRepository.removeStatements(m_xName, xSubject, xPredicate, xObject);
}

uno::Reference<container::XEnumeration> SAL_CALL
MemoryNamedGraph::getStatements(const uno::Reference<rdf::XResource>& xSubject,
                                const uno::Reference<rdf::XURI>& xPredicate,
                                const uno::Reference<rdf::XNode>& xObject)
{
    return m_rRepository.graphStatements(m_xName, xSubject, xPredicate, xObject);
}

} // namespace

extern "C" SAL_DLLPUBLIC_EXPORT css::uno::XInterface* unoxml_rdfRepository_get_implementation(
    css::uno::XComponentContext* pContext, css::uno::Sequence<css::uno::Any> const&)
{
    return cppu::acquire(new MemoryRepository(pContext));
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
