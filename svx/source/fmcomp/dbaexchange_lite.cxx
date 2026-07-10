/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <svx/dbaexchange.hxx>

namespace svx
{
using namespace ::com::sun::star;

OColumnTransferable::OColumnTransferable(ColumnTransferFormatFlags nFormats)
    : m_nFormatFlags(nFormats)
{
}

OColumnTransferable::OColumnTransferable(const uno::Reference<beans::XPropertySet>&,
                                         const OUString&,
                                         const uno::Reference<beans::XPropertySet>&,
                                         const uno::Reference<sdbc::XConnection>&,
                                         ColumnTransferFormatFlags nFormats)
    : m_nFormatFlags(nFormats)
{
}

void OColumnTransferable::setDescriptor(const ODataAccessDescriptor& rDescriptor)
{
    m_aDescriptor = rDescriptor;
}

bool OColumnTransferable::canExtractColumnDescriptor(const DataFlavorExVector&,
                                                     ColumnTransferFormatFlags)
{
    return false;
}

bool OColumnTransferable::extractColumnDescriptor(const TransferableDataHelper&, OUString&,
                                                  OUString&, OUString&, sal_Int32&, OUString&,
                                                  OUString&)
{
    return false;
}

ODataAccessDescriptor OColumnTransferable::extractColumnDescriptor(const TransferableDataHelper&)
{
    return ODataAccessDescriptor();
}

void OColumnTransferable::AddSupportedFormats()
{
}

bool OColumnTransferable::GetData(const datatransfer::DataFlavor&, const OUString&)
{
    return false;
}

SotClipboardFormatId OColumnTransferable::getDescriptorFormatId()
{
    return SotClipboardFormatId::NONE;
}

void OColumnTransferable::implConstruct(const OUString&, const OUString&, sal_Int32,
                                        const OUString&, const OUString&)
{
}

ODataAccessObjectTransferable::ODataAccessObjectTransferable() = default;

ODataAccessObjectTransferable::ODataAccessObjectTransferable(
    const uno::Reference<beans::XPropertySet>&)
{
}

void ODataAccessObjectTransferable::Update(const OUString&, sal_Int32, const OUString&,
                                           const uno::Reference<sdbc::XConnection>&)
{
}

void ODataAccessObjectTransferable::Update(const OUString&, sal_Int32, const OUString&)
{
}

bool ODataAccessObjectTransferable::canExtractObjectDescriptor(const DataFlavorExVector&)
{
    return false;
}

ODataAccessDescriptor
ODataAccessObjectTransferable::extractObjectDescriptor(const TransferableDataHelper&)
{
    return ODataAccessDescriptor();
}

void ODataAccessObjectTransferable::AddSupportedFormats()
{
}

bool ODataAccessObjectTransferable::GetData(const datatransfer::DataFlavor&, const OUString&)
{
    return false;
}

void ODataAccessObjectTransferable::ObjectReleased()
{
    m_aDescriptor.clear();
}

void ODataAccessObjectTransferable::addCompatibleSelectionDescription(const uno::Sequence<uno::Any>&)
{
}

void ODataAccessObjectTransferable::construct(const OUString&, const OUString&, sal_Int32,
                                              const OUString&,
                                              const uno::Reference<sdbc::XConnection>&,
                                              bool, const OUString&)
{
}

OMultiColumnTransferable::OMultiColumnTransferable() = default;

void OMultiColumnTransferable::setDescriptors(const uno::Sequence<beans::PropertyValue>& rDescriptors)
{
    m_aDescriptors = rDescriptors;
}

bool OMultiColumnTransferable::canExtractDescriptor(const DataFlavorExVector&)
{
    return false;
}

uno::Sequence<beans::PropertyValue>
OMultiColumnTransferable::extractDescriptor(const TransferableDataHelper&)
{
    return uno::Sequence<beans::PropertyValue>();
}

void OMultiColumnTransferable::AddSupportedFormats()
{
}

bool OMultiColumnTransferable::GetData(const datatransfer::DataFlavor&, const OUString&)
{
    return false;
}

void OMultiColumnTransferable::ObjectReleased()
{
    m_aDescriptors.realloc(0);
}

SotClipboardFormatId OMultiColumnTransferable::getDescriptorFormatId()
{
    return SotClipboardFormatId::NONE;
}
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
