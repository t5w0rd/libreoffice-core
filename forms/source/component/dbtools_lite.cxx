/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <connectivity/FValue.hxx>
#include <connectivity/dbconversion.hxx>
#include <connectivity/dbtools.hxx>
#include <connectivity/formattedcolumnvalue.hxx>

#include <com/sun/star/beans/XPropertySet.hpp>
#include <com/sun/star/container/XNameAccess.hpp>
#include <com/sun/star/sdb/XColumn.hpp>
#include <com/sun/star/sdb/XColumnUpdate.hpp>
#include <com/sun/star/sdbc/DataType.hpp>
#include <com/sun/star/sdbc/SQLException.hpp>
#include <com/sun/star/sdbc/XConnection.hpp>
#include <com/sun/star/sdbc/XRow.hpp>
#include <com/sun/star/sdbc/XRowSet.hpp>
#include <com/sun/star/sdbc/XDatabaseMetaData.hpp>
#include <com/sun/star/uno/Any.hxx>
#include <com/sun/star/util/Date.hpp>
#include <com/sun/star/util/DateTime.hpp>
#include <com/sun/star/util/NumberFormat.hpp>
#include <com/sun/star/util/Time.hpp>
#include <com/sun/star/util/XNumberFormatter.hpp>

#include <comphelper/date.hxx>
#include <comphelper/property.hxx>
#include <o3tl/any.hxx>
#include <o3tl/string_view.hxx>
#include <rtl/math.hxx>
#include <rtl/ustrbuf.hxx>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <sstream>
#include <iomanip>
#include <utility>

using namespace css;

namespace
{
constexpr sal_Int64 nanoSecInSec = 1000000000;
constexpr sal_Int16 secInMin = 60;
constexpr sal_Int16 minInHour = 60;
constexpr double nanoSecondsPerDay = nanoSecInSec * secInMin * minInHour * 24.0;

sal_Int32 absoluteDays(const util::Date& rDate)
{
    if (rDate.Day == 0 && rDate.Month == 0 && rDate.Year == 0)
        return 0;
    return comphelper::date::convertDateToDaysNormalizing(rDate.Day, rDate.Month, rDate.Year);
}

sal_Int32 toDaysFromNullDate(const util::Date& rDate, const util::Date& rNullDate)
{
    return absoluteDays(rDate) - absoluteDays(rNullDate);
}

void addDaysToDate(util::Date& rDate, sal_Int32 nDays)
{
    sal_Int64 nAbsolute = absoluteDays(rDate) + nDays;
    if (nAbsolute <= 0)
    {
        rDate = util::Date(1, 1, 1);
        return;
    }
    if (nAbsolute > 11967896)
    {
        rDate = util::Date(31, 12, 9999);
        return;
    }
    comphelper::date::convertDaysToDate(nAbsolute, rDate.Day, rDate.Month, rDate.Year);
}

OUString anyToString(const uno::Any& rAny)
{
    OUString sValue;
    if (rAny >>= sValue)
        return sValue;

    sal_Int32 nInt32 = 0;
    if (rAny >>= nInt32)
        return OUString::number(nInt32);

    sal_Int16 nInt16 = 0;
    if (rAny >>= nInt16)
        return OUString::number(nInt16);

    sal_Int64 nInt64 = 0;
    if (rAny >>= nInt64)
        return OUString::number(nInt64);

    double fDouble = 0.0;
    if (rAny >>= fDouble)
        return OUString::number(fDouble);

    bool bBool = false;
    if (rAny >>= bBool)
        return bBool ? u"1"_ustr : u"0"_ustr;

    return OUString();
}
}

namespace dbtools::DBTypeConversion
{
util::Date const& getStandardDate()
{
    static util::Date STANDARD_DB_DATE(30, 12, 1899);
    return STANDARD_DB_DATE;
}

util::Date toDate(sal_Int32 nVal)
{
    return util::Date(static_cast<sal_uInt16>(nVal % 100),
                      static_cast<sal_uInt16>((nVal / 100) % 100),
                      static_cast<sal_uInt16>(nVal / 10000));
}

util::Time toTime(sal_Int64 nVal)
{
    sal_uInt64 nAbs = static_cast<sal_uInt64>(nVal >= 0 ? nVal : -nVal);
    return util::Time(nAbs % nanoSecInSec, (nAbs / nanoSecInSec) % 100,
                      (nAbs / 100000000000LL) % 100, nAbs / 10000000000000LL, false);
}

sal_Int64 getNsFromTime(const util::Time& rVal)
{
    return rVal.NanoSeconds + rVal.Seconds * nanoSecInSec
           + rVal.Minutes * (secInMin * nanoSecInSec)
           + rVal.Hours * (minInHour * secInMin * nanoSecInSec);
}

sal_Int32 toDays(const util::Date& rVal, const util::Date& rNullDate)
{
    return toDaysFromNullDate(rVal, rNullDate);
}

double toDouble(const util::Date& rVal, const util::Date& rNullDate)
{
    return static_cast<double>(toDays(rVal, rNullDate));
}

double toDouble(const util::Time& rVal)
{
    return static_cast<double>(getNsFromTime(rVal)) / nanoSecondsPerDay;
}

double toDouble(const util::DateTime& rVal, const util::Date& rNullDate)
{
    return toDouble(util::Date(rVal.Day, rVal.Month, rVal.Year), rNullDate)
           + toDouble(util::Time(rVal.NanoSeconds, rVal.Seconds, rVal.Minutes, rVal.Hours,
                                 rVal.IsUTC));
}

util::Date toDate(double fValue, const util::Date& rNullDate)
{
    util::Date aDate = rNullDate;
    if (std::isfinite(fValue))
        addDaysToDate(aDate, static_cast<sal_Int32>(std::trunc(fValue)));
    return aDate;
}

util::Time toTime(double fValue, short nDigits)
{
    const double fDays = std::trunc(fValue);
    double fSeconds = (fValue - fDays) * (nanoSecondsPerDay / nanoSecInSec);
    fSeconds = rtl::math::round(fSeconds, nDigits);
    sal_Int64 nNS = static_cast<sal_Int64>(fSeconds * nanoSecInSec);
    if (nNS < 0)
        nNS = -nNS;

    sal_Int32 nSeconds = nNS / nanoSecInSec;
    sal_Int32 nMinutes = nSeconds / secInMin;
    return util::Time(nNS % nanoSecInSec, nSeconds % secInMin, nMinutes % minInHour,
                      nMinutes / minInHour, false);
}

util::DateTime toDateTime(double fValue, const util::Date& rNullDate)
{
    util::Date aDate = toDate(fValue, rNullDate);
    util::Time aTime = toTime(fValue, 6);
    return util::DateTime(aTime.NanoSeconds, aTime.Seconds, aTime.Minutes, aTime.Hours,
                          aDate.Day, aDate.Month, aDate.Year, false);
}

util::Date toDate(std::u16string_view sSQLDate)
{
    sal_Int32 nIndex = 0;
    sal_uInt16 nYear = static_cast<sal_uInt16>(o3tl::toInt32(o3tl::getToken(sSQLDate, 0, '-', nIndex)));
    sal_uInt16 nMonth = nIndex == -1 ? 0
                                      : static_cast<sal_uInt16>(o3tl::toInt32(o3tl::getToken(sSQLDate, 0, '-', nIndex)));
    sal_uInt16 nDay = nIndex == -1 ? 0
                                    : static_cast<sal_uInt16>(o3tl::toInt32(o3tl::getToken(sSQLDate, 0, '-', nIndex)));
    return util::Date(nDay, nMonth, nYear);
}

util::Time toTime(std::u16string_view sSQLTime)
{
    sal_Int32 nIndex = 0;
    sal_uInt16 nHour = static_cast<sal_uInt16>(o3tl::toInt32(o3tl::getToken(sSQLTime, 0, ':', nIndex)));
    sal_uInt16 nMinute = nIndex == -1 ? 0
                                       : static_cast<sal_uInt16>(o3tl::toInt32(o3tl::getToken(sSQLTime, 0, ':', nIndex)));
    sal_uInt16 nSecond = nIndex == -1 ? 0
                                       : static_cast<sal_uInt16>(o3tl::toInt32(o3tl::getToken(sSQLTime, 0, ':', nIndex)));
    return util::Time(0, nSecond, nMinute, nHour, false);
}

util::DateTime toDateTime(const OUString& sSQLDateTime)
{
    sal_Int32 nSeparator = sSQLDateTime.indexOf(' ');
    util::Date aDate = toDate(nSeparator == -1 ? sSQLDateTime : sSQLDateTime.subView(0, nSeparator));
    util::Time aTime = nSeparator == -1 ? util::Time() : toTime(sSQLDateTime.subView(nSeparator + 1));
    return util::DateTime(aTime.NanoSeconds, aTime.Seconds, aTime.Minutes, aTime.Hours,
                          aDate.Day, aDate.Month, aDate.Year, false);
}

OUString toDateString(const util::Date& rDate)
{
    std::ostringstream aStream;
    aStream.fill('0');
    aStream << std::setw(4) << rDate.Year << "-" << std::setw(2) << rDate.Month << "-"
            << std::setw(2) << rDate.Day;
    return OUString::createFromAscii(aStream.str());
}

OUString toTimeStringS(const util::Time& rTime)
{
    std::ostringstream aStream;
    aStream.fill('0');
    aStream << std::setw(2) << rTime.Hours << ":" << std::setw(2) << rTime.Minutes << ":"
            << std::setw(2) << rTime.Seconds;
    return OUString::createFromAscii(aStream.str());
}

OUString toTimeString(const util::Time& rTime)
{
    std::ostringstream aStream;
    aStream.fill('0');
    aStream << std::setw(2) << rTime.Hours << ":" << std::setw(2) << rTime.Minutes << ":"
            << std::setw(2) << rTime.Seconds << "." << std::setw(9) << rTime.NanoSeconds;
    return OUString::createFromAscii(aStream.str());
}

OUString toDateTimeString(const util::DateTime& rDateTime)
{
    return toDateString(util::Date(rDateTime.Day, rDateTime.Month, rDateTime.Year)) + " "
           + toTimeString(util::Time(rDateTime.NanoSeconds, rDateTime.Seconds,
                                     rDateTime.Minutes, rDateTime.Hours, rDateTime.IsUTC));
}

double getValue(const uno::Reference<sdb::XColumn>& xColumn, const util::Date& rNullDate)
{
    if (!xColumn.is())
        return 0.0;
    try
    {
        return toDouble(xColumn->getDate(), rNullDate);
    }
    catch (const uno::Exception&)
    {
        return 0.0;
    }
}

void setValue(const uno::Reference<sdb::XColumnUpdate>& xColumn, const util::Date& rNullDate,
              const double& rValue, sal_Int16 nKeyType)
{
    if (!xColumn.is())
        return;
    if (nKeyType & util::NumberFormat::DATE)
        xColumn->updateDate(toDate(rValue, rNullDate));
    else if (nKeyType & util::NumberFormat::TIME)
        xColumn->updateTime(toTime(rValue));
    else
        xColumn->updateDouble(rValue);
}
}

namespace connectivity
{
void ORowSetValue::free() noexcept
{
    if (m_eTypeKind == sdbc::DataType::VARCHAR && m_aValue.m_pString)
        rtl_uString_release(m_aValue.m_pString);
    else if (m_eTypeKind == sdbc::DataType::DATE)
        delete static_cast<util::Date*>(m_aValue.m_pValue);
    else if (m_eTypeKind == sdbc::DataType::TIME)
        delete static_cast<util::Time*>(m_aValue.m_pValue);
    else if (m_eTypeKind == sdbc::DataType::TIMESTAMP)
        delete static_cast<util::DateTime*>(m_aValue.m_pValue);
    else if (m_eTypeKind == sdbc::DataType::OTHER && m_aValue.m_pValue)
        delete static_cast<uno::Any*>(m_aValue.m_pValue);
    m_aValue.m_pString = nullptr;
}

void ORowSetValue::setTypeKind(sal_Int32 eType)
{
    if (m_eTypeKind == eType)
        return;
    OUString sValue = getString();
    free();
    m_eTypeKind = eType;
    m_bNull = true;
    if (!sValue.isEmpty())
        operator=(sValue);
}

ORowSetValue& ORowSetValue::operator=(const ORowSetValue& rOther)
{
    if (this == &rOther)
        return *this;
    free();
    m_eTypeKind = rOther.m_eTypeKind;
    m_bNull = rOther.m_bNull;
    m_bBound = rOther.m_bBound;
    m_bModified = rOther.m_bModified;
    m_bSigned = rOther.m_bSigned;
    if (rOther.m_bNull)
        return *this;

    switch (rOther.m_eTypeKind)
    {
        case sdbc::DataType::VARCHAR:
        case sdbc::DataType::CHAR:
        case sdbc::DataType::LONGVARCHAR:
            rtl_uString_assign(&m_aValue.m_pString, rOther.m_aValue.m_pString);
            break;
        case sdbc::DataType::INTEGER:
            m_aValue.m_nInt32 = rOther.m_aValue.m_nInt32;
            break;
        case sdbc::DataType::SMALLINT:
            m_aValue.m_nInt16 = rOther.m_aValue.m_nInt16;
            break;
        case sdbc::DataType::BIGINT:
            m_aValue.m_nInt64 = rOther.m_aValue.m_nInt64;
            break;
        case sdbc::DataType::DOUBLE:
        case sdbc::DataType::REAL:
            m_aValue.m_nDouble = rOther.m_aValue.m_nDouble;
            break;
        case sdbc::DataType::BIT:
        case sdbc::DataType::BOOLEAN:
            m_aValue.m_bBool = rOther.m_aValue.m_bBool;
            break;
        case sdbc::DataType::DATE:
            m_aValue.m_pValue = new util::Date(*static_cast<util::Date*>(rOther.m_aValue.m_pValue));
            break;
        case sdbc::DataType::TIME:
            m_aValue.m_pValue = new util::Time(*static_cast<util::Time*>(rOther.m_aValue.m_pValue));
            break;
        case sdbc::DataType::TIMESTAMP:
            m_aValue.m_pValue = new util::DateTime(*static_cast<util::DateTime*>(rOther.m_aValue.m_pValue));
            break;
        case sdbc::DataType::OTHER:
            m_aValue.m_pValue = new uno::Any(*static_cast<uno::Any*>(rOther.m_aValue.m_pValue));
            break;
        default:
            m_aValue.m_pString = nullptr;
            m_bNull = true;
            break;
    }
    return *this;
}

ORowSetValue& ORowSetValue::operator=(ORowSetValue&& rOther) noexcept
{
    if (this == &rOther)
        return *this;
    free();
    m_aValue = rOther.m_aValue;
    m_eTypeKind = rOther.m_eTypeKind;
    m_bNull = rOther.m_bNull;
    m_bBound = rOther.m_bBound;
    m_bModified = rOther.m_bModified;
    m_bSigned = rOther.m_bSigned;
    rOther.m_aValue.m_pString = nullptr;
    rOther.m_bNull = true;
    return *this;
}

ORowSetValue& ORowSetValue::operator=(bool bValue)
{
    free();
    m_eTypeKind = sdbc::DataType::BOOLEAN;
    m_aValue.m_bBool = bValue;
    m_bNull = false;
    return *this;
}

ORowSetValue& ORowSetValue::operator=(sal_Int8 nValue)
{
    return operator=(static_cast<sal_Int32>(nValue));
}

ORowSetValue& ORowSetValue::operator=(sal_Int16 nValue)
{
    free();
    m_eTypeKind = sdbc::DataType::SMALLINT;
    m_aValue.m_nInt16 = nValue;
    m_bNull = false;
    return *this;
}

ORowSetValue& ORowSetValue::operator=(sal_uInt16 nValue)
{
    return operator=(static_cast<sal_Int32>(nValue));
}

ORowSetValue& ORowSetValue::operator=(sal_Int32 nValue)
{
    free();
    m_eTypeKind = sdbc::DataType::INTEGER;
    m_aValue.m_nInt32 = nValue;
    m_bNull = false;
    return *this;
}

ORowSetValue& ORowSetValue::operator=(sal_uInt32 nValue)
{
    return operator=(static_cast<sal_Int64>(nValue));
}

ORowSetValue& ORowSetValue::operator=(sal_Int64 nValue)
{
    free();
    m_eTypeKind = sdbc::DataType::BIGINT;
    m_aValue.m_nInt64 = nValue;
    m_bNull = false;
    return *this;
}

ORowSetValue& ORowSetValue::operator=(sal_uInt64 nValue)
{
    return operator=(static_cast<sal_Int64>(std::min<sal_uInt64>(nValue, SAL_MAX_INT64)));
}

ORowSetValue& ORowSetValue::operator=(double fValue)
{
    free();
    m_eTypeKind = sdbc::DataType::DOUBLE;
    m_aValue.m_nDouble = fValue;
    m_bNull = false;
    return *this;
}

ORowSetValue& ORowSetValue::operator=(float fValue)
{
    return operator=(static_cast<double>(fValue));
}

ORowSetValue& ORowSetValue::operator=(const util::Date& rValue)
{
    free();
    m_eTypeKind = sdbc::DataType::DATE;
    m_aValue.m_pValue = new util::Date(rValue);
    m_bNull = false;
    return *this;
}

ORowSetValue& ORowSetValue::operator=(const util::Time& rValue)
{
    free();
    m_eTypeKind = sdbc::DataType::TIME;
    m_aValue.m_pValue = new util::Time(rValue);
    m_bNull = false;
    return *this;
}

ORowSetValue& ORowSetValue::operator=(const util::DateTime& rValue)
{
    free();
    m_eTypeKind = sdbc::DataType::TIMESTAMP;
    m_aValue.m_pValue = new util::DateTime(rValue);
    m_bNull = false;
    return *this;
}

ORowSetValue& ORowSetValue::operator=(const OUString& rValue)
{
    free();
    m_eTypeKind = sdbc::DataType::VARCHAR;
    rtl_uString_assign(&m_aValue.m_pString, rValue.pData);
    m_bNull = false;
    return *this;
}

ORowSetValue& ORowSetValue::operator=(const uno::Sequence<sal_Int8>&)
{
    setNull();
    return *this;
}

ORowSetValue& ORowSetValue::operator=(const uno::Any& rAny)
{
    OUString sValue;
    if (rAny >>= sValue)
        return operator=(sValue);
    sal_Int32 nInt = 0;
    if (rAny >>= nInt)
        return operator=(nInt);
    double fDouble = 0.0;
    if (rAny >>= fDouble)
        return operator=(fDouble);
    bool bBool = false;
    if (rAny >>= bBool)
        return operator=(bBool);
    free();
    m_eTypeKind = sdbc::DataType::OTHER;
    m_aValue.m_pValue = new uno::Any(rAny);
    m_bNull = !rAny.hasValue();
    return *this;
}

bool ORowSetValue::operator==(const ORowSetValue& rOther) const
{
    if (isNull() || rOther.isNull())
        return isNull() == rOther.isNull();
    return getString() == rOther.getString();
}

uno::Any ORowSetValue::makeAny() const
{
    uno::Any aAny;
    if (m_bNull)
        return aAny;
    switch (m_eTypeKind)
    {
        case sdbc::DataType::INTEGER:
            aAny <<= m_aValue.m_nInt32;
            break;
        case sdbc::DataType::SMALLINT:
            aAny <<= m_aValue.m_nInt16;
            break;
        case sdbc::DataType::BIGINT:
            aAny <<= m_aValue.m_nInt64;
            break;
        case sdbc::DataType::DOUBLE:
        case sdbc::DataType::REAL:
            aAny <<= m_aValue.m_nDouble;
            break;
        case sdbc::DataType::BIT:
        case sdbc::DataType::BOOLEAN:
            aAny <<= m_aValue.m_bBool;
            break;
        case sdbc::DataType::DATE:
            aAny <<= *static_cast<util::Date*>(m_aValue.m_pValue);
            break;
        case sdbc::DataType::TIME:
            aAny <<= *static_cast<util::Time*>(m_aValue.m_pValue);
            break;
        case sdbc::DataType::TIMESTAMP:
            aAny <<= *static_cast<util::DateTime*>(m_aValue.m_pValue);
            break;
        case sdbc::DataType::OTHER:
            aAny = *static_cast<uno::Any*>(m_aValue.m_pValue);
            break;
        default:
            aAny <<= getString();
            break;
    }
    return aAny;
}

OUString ORowSetValue::getString() const
{
    if (m_bNull)
        return OUString();
    switch (m_eTypeKind)
    {
        case sdbc::DataType::VARCHAR:
        case sdbc::DataType::CHAR:
        case sdbc::DataType::LONGVARCHAR:
            return OUString(m_aValue.m_pString);
        case sdbc::DataType::INTEGER:
            return OUString::number(m_aValue.m_nInt32);
        case sdbc::DataType::SMALLINT:
            return OUString::number(m_aValue.m_nInt16);
        case sdbc::DataType::BIGINT:
            return OUString::number(m_aValue.m_nInt64);
        case sdbc::DataType::DOUBLE:
        case sdbc::DataType::REAL:
            return OUString::number(m_aValue.m_nDouble);
        case sdbc::DataType::BIT:
        case sdbc::DataType::BOOLEAN:
            return m_aValue.m_bBool ? u"1"_ustr : u"0"_ustr;
        case sdbc::DataType::DATE:
            return dbtools::DBTypeConversion::toDateString(*static_cast<util::Date*>(m_aValue.m_pValue));
        case sdbc::DataType::TIME:
            return dbtools::DBTypeConversion::toTimeString(*static_cast<util::Time*>(m_aValue.m_pValue));
        case sdbc::DataType::TIMESTAMP:
            return dbtools::DBTypeConversion::toDateTimeString(*static_cast<util::DateTime*>(m_aValue.m_pValue));
        case sdbc::DataType::OTHER:
            return anyToString(*static_cast<uno::Any*>(m_aValue.m_pValue));
        default:
            return OUString();
    }
}

void ORowSetValue::fill(const uno::Any& rValue)
{
    operator=(rValue);
}

void ORowSetValue::fill(sal_Int32, sal_Int32, const uno::Reference<sdbc::XRow>&)
{
    setNull();
}

void ORowSetValue::fill(sal_Int32, sal_Int32, bool, const uno::Reference<sdbc::XRow>&)
{
    setNull();
}

void ORowSetValue::fill(const sal_Int32, const uno::Reference<sdb::XColumn>& rxColumn)
{
    if (rxColumn.is())
        operator=(rxColumn->getString());
    else
        setNull();
}
}

namespace dbtools
{
uno::Reference<sdbc::XConnection> getConnection(const uno::Reference<sdbc::XRowSet>&)
{
    return nullptr;
}

uno::Reference<container::XNameAccess> getTableFields(const uno::Reference<sdbc::XConnection>&,
                                                      const OUString&)
{
    return nullptr;
}

sdbc::SQLException prependErrorInfo(const sdbc::SQLException& rException,
                                    const uno::Reference<uno::XInterface>&,
                                    const OUString& rAdditionalError,
                                    const StandardSQLState)
{
    sdbc::SQLException aException(rException);
    if (!rAdditionalError.isEmpty())
        aException.Message = rAdditionalError + u": "_ustr + aException.Message;
    return aException;
}

uno::Reference<util::XNumberFormatsSupplier> getNumberFormats(
    const uno::Reference<sdbc::XConnection>&, bool,
    const uno::Reference<uno::XComponentContext>&)
{
    return nullptr;
}

OUString quoteName(std::u16string_view rQuote, const OUString& rName)
{
    OUString sQuote(rQuote);
    return sQuote.isEmpty() ? rName : sQuote + rName + sQuote;
}

void qualifiedNameComponents(const uno::Reference<sdbc::XDatabaseMetaData>&,
                             const OUString& rQualifiedName, OUString& rCatalog,
                             OUString& rSchema, OUString& rName, EComposeRule)
{
    rCatalog.clear();
    rSchema.clear();
    rName = rQualifiedName;
}

OUString composeTableNameForSelect(const uno::Reference<sdbc::XConnection>&, const OUString&,
                                   const OUString&, const OUString& rName)
{
    return rName;
}

void TransferFormComponentProperties(const uno::Reference<beans::XPropertySet>& rxOld,
                                     const uno::Reference<beans::XPropertySet>& rxNew,
                                     const lang::Locale&)
{
    static const OUString aNames[] = { u"Name"_ustr, u"Tag"_ustr, u"HelpText"_ustr,
                                       u"HelpURL"_ustr };
    if (!rxOld.is() || !rxNew.is())
        return;
    for (const auto& rName : aNames)
    {
        try
        {
            if (comphelper::hasProperty(rName, rxOld) && comphelper::hasProperty(rName, rxNew))
                rxNew->setPropertyValue(rName, rxOld->getPropertyValue(rName));
        }
        catch (const uno::Exception&)
        {
        }
    }
}

struct FormattedColumnValue_Data
{
    uno::Reference<sdb::XColumn> xColumn;
    uno::Reference<sdb::XColumnUpdate> xColumnUpdate;
};

FormattedColumnValue::FormattedColumnValue(const uno::Reference<uno::XComponentContext>&,
                                           const uno::Reference<sdbc::XRowSet>&,
                                           const uno::Reference<beans::XPropertySet>& rxColumn)
    : m_pData(new FormattedColumnValue_Data)
{
    m_pData->xColumn.set(rxColumn, uno::UNO_QUERY);
    m_pData->xColumnUpdate.set(rxColumn, uno::UNO_QUERY);
}

FormattedColumnValue::FormattedColumnValue(const uno::Reference<util::XNumberFormatter>&,
                                           const uno::Reference<beans::XPropertySet>& rxColumn)
    : m_pData(new FormattedColumnValue_Data)
{
    m_pData->xColumn.set(rxColumn, uno::UNO_QUERY);
    m_pData->xColumnUpdate.set(rxColumn, uno::UNO_QUERY);
}

FormattedColumnValue::~FormattedColumnValue() = default;

sal_Int16 FormattedColumnValue::getKeyType() const
{
    return 0;
}

const uno::Reference<sdb::XColumn>& FormattedColumnValue::getColumn() const
{
    return m_pData->xColumn;
}

bool FormattedColumnValue::setFormattedValue(const OUString& rFormattedStringValue) const
{
    if (!m_pData->xColumnUpdate.is())
        return false;
    try
    {
        m_pData->xColumnUpdate->updateString(rFormattedStringValue);
        return true;
    }
    catch (const uno::Exception&)
    {
        return false;
    }
}

OUString FormattedColumnValue::getFormattedValue() const
{
    if (!m_pData->xColumn.is())
        return OUString();
    try
    {
        return m_pData->xColumn->getString();
    }
    catch (const uno::Exception&)
    {
        return OUString();
    }
}
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
