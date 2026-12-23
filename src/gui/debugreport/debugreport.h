//////////////////////////////////////////////////////////////////////////////
//
// WordTsar - Wordstar clone for modern systems http://wordtsar.ca
// Copyright (C) 2018 Gerald Brandt
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU Affero General Public License as
// published by the Free Software Foundation, either version 3 of the
// License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU Affero General Public License for more details.
//
// You should have received a copy of the GNU Affero General Public License
// along with this program.  If not, see <http://www.gnu.org/licenses/>.
//
//////////////////////////////////////////////////////////////////////////////

#ifndef DEBUGREPORT_H
#define DEBUGREPORT_H

#include <QSysInfo>
#include <QString>
#include <QWidget>

#include <string>

class cDebugReport : QWidget
{
    Q_OBJECT

    // =================================================================
    // METHODS
    // =================================================================
public:
    cDebugReport(QWidget *parent = nullptr);
    ~cDebugReport(void);

    void SetName(std::string name) ;
    void SetBacktraceFile(const std::string &path) { mBacktraceFile = path; }
    void Show(void) ;
    void Coalesce(void) ;

private:
    void GetSystemInfo(void) ;

    void DisplayMessage(void) ;
    bool AddNotes(const std::string &notes) ;

    bool FindCoreDump(std::string &dir, std::string &corefilename) ;

    // =================================================================
    // MEMBER VARIABLES
    // =================================================================
private:
    QString mBuildCPU ;
    QString mCurrentCPU ;
    QString mKernel ;
    QString mKernelVersion ;
    QString mPrettyProduct ;

    std::string mName ;
    std::string mPath ;
    std::string mBacktraceFile ;    // the stack trace of this process, written when it crashes
    std::string mZipName ;      // the ZIP of this report, empty until it is created
} ;

#endif