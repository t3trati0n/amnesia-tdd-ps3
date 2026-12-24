/*
 * Copyright © 2009-2020 Frictional Games
 * 
 * This file is part of Amnesia: The Dark Descent.
 * 
 * Amnesia: The Dark Descent is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version. 

 * Amnesia: The Dark Descent is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * 
 * You should have received a copy of the GNU General Public License
 * along with Amnesia: The Dark Descent.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "impl/XmlDocumentTiny.h"

#include "system/LowLevelSystem.h"
#include "system/Platform.h"
#include "system/String.h"

#include "impl/TinyXmlFileLoader.h"
#include "impl/tinyXML/tinyxml.h"
#include <stdio.h>
#if defined(HPL2_PS3)
#include "impl/PS3SmallFiles.h"
#include <string.h>
#include <vector>
#endif

namespace hpl {

#if defined(HPL2_PS3)
	namespace
	{
		// Builds the engine's tree straight from the file, through a small
		// window. TinyXML needs the whole text in one piece and then a second
		// tree: 10 MB at once, and far more in total, for the biggest map.
		// Knows elements, attributes and comments, which is all the game's
		// files have. Returns false for anything else, TinyXML then decides.
		class cPs3XmlReader
		{
		public:
			cPs3XmlReader(const char* apData, size_t alSize) : mpFile(NULL), mpPos(apData), mpEnd(apData + alSize) {}
			cPs3XmlReader(FILE* apFile) : mpFile(apFile), mpPos(mvBuffer), mpEnd(mvBuffer) {}

			bool Read(cXmlElement* apRoot)
			{
				bool bRootDone = false;
				std::vector<cXmlElement*> vOpen;
				tString sName, sValue;
				int c = Get();
				if(c == 0xEF)
				{
					if(Get() != 0xBB || Get() != 0xBF) return false;
					c = Get();
				}
				for(;; c = Get())
				{
					// The game's trees have no text nodes.
					while(c != '<' && c >= 0)
					{
						if(vOpen.empty() && !IsSpace(c)) return false;
						c = Get();
					}
					if(c < 0) return bRootDone && vOpen.empty();
					c = Get();
					if(c == '?')
					{
						int lLast = 0;
						while((c = Get()) >= 0 && !(lLast == '?' && c == '>')) lLast = c;
						if(c < 0) return false;
						continue;
					}
					if(c == '!')
					{
						if(Get() != '-' || Get() != '-') return false;
						int lDashes = 0;
						while((c = Get()) >= 0 && !(lDashes >= 2 && c == '>')) lDashes = c == '-' ? lDashes + 1 : 0;
						if(c < 0) return false;
						continue;
					}
					if(c == '/')
					{
						c = Name(Get(), sName);
						while(IsSpace(c)) c = Get();
						if(c != '>' || vOpen.empty() || vOpen.back()->GetValue() != sName) return false;
						vOpen.pop_back();
						if(vOpen.empty()) bRootDone = true;
						continue;
					}

					c = Name(c, sName);
					if(sName.empty() || bRootDone) return false;
					cXmlElement* pElem = vOpen.empty() ? apRoot : vOpen.back()->CreateChildElement();
					pElem->SetValue(sName);
					while(true)
					{
						while(IsSpace(c)) c = Get();
						if(c == '>') { vOpen.push_back(pElem); break; }
						if(c == '/')
						{
							if(Get() != '>') return false;
							if(vOpen.empty()) bRootDone = true;
							break;
						}
						c = Name(c, sName);
						if(sName.empty()) return false;
						while(IsSpace(c)) c = Get();
						if(c != '=') return false;
						c = Get();
						while(IsSpace(c)) c = Get();
						if((c != '"' && c != '\'') || !Value(c, sValue)) return false;
						tString& sDest = (*pElem->GetAttributeMap())[sName];
						if(!sDest.empty()) return false;
						sDest = sValue;
						c = Get();
					}
				}
			}

		private:
			static bool IsSpace(int c) { return c == ' ' || (c >= 9 && c <= 13); }

			int Get()
			{
				if(mpPos == mpEnd)
				{
					if(mpFile == NULL) return -1;
					const size_t lRead = fread(mvBuffer, 1, sizeof(mvBuffer), mpFile);
					if(lRead == 0) return -1;
					mpPos = mvBuffer;
					mpEnd = mvBuffer + lRead;
				}
				return (unsigned char)*mpPos++;
			}

			// Returns the character after the name.
			int Name(int c, tString& asName)
			{
				asName.clear();
				if(!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_')) return c;
				while((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
					c == '_' || c == '-' || c == '.' || c == ':')
				{
					asName += (char)c;
					c = Get();
				}
				return c;
			}

			bool Value(int alQuote, tString& asValue)
			{
				asValue.clear();
				for(int c = Get(); c != alQuote; c = Get())
				{
					if(c <= 0 || c == '\r') return false;
					if(c == '&')
					{
						char vName[6];
						int i = 0;
						while(i < 5 && (c = Get()) > 0 && c != ';' && c != alQuote) vName[i++] = (char)c;
						vName[i] = 0;
						if(c != ';') return false;
						if(!strcmp(vName, "amp")) c = '&';
						else if(!strcmp(vName, "lt")) c = '<';
						else if(!strcmp(vName, "gt")) c = '>';
						else if(!strcmp(vName, "quot")) c = '"';
						else if(!strcmp(vName, "apos")) c = '\'';
						else return false;
					}
					asValue += (char)c;
				}
				return true;
			}

			FILE* mpFile;
			const char* mpPos;
			const char* mpEnd;
			char mvBuffer[16 * 1024];
		};

		bool Ps3ReadXml(const tWString& asPath, cXmlElement* apRoot)
		{
			size_t lSize = 0;
			if(const char* pData = PS3SmallFileData(cString::To8Char(asPath), lSize))
				return cPs3XmlReader(pData, lSize).Read(apRoot);
			FILE* pFile = cPlatform::OpenFile(asPath, _W("rb"));
			if(pFile == NULL) return false;
			setvbuf(pFile, NULL, _IONBF, 0);
			const bool bOk = cPs3XmlReader(pFile).Read(apRoot);
			fclose(pFile);
			return bOk;
		}

	}
#endif

	//////////////////////////////////////////////////////////////////////////
	// PUBLIC METHODS
	//////////////////////////////////////////////////////////////////////////

	//-----------------------------------------------------------------------

	void cXmlDocumentTiny::SaveToString(tString *apDestData)
	{
		TiXmlDocument *pXmlDoc = hplNew( TiXmlDocument, () );

		pXmlDoc->InsertEndChild(TiXmlElement(""));
		SaveToTinyXMLData(pXmlDoc->FirstChildElement(), this);

		*apDestData = "";
		*apDestData << *pXmlDoc;
		
		hplDelete( pXmlDoc );
	}
	
	//-----------------------------------------------------------------------

	bool cXmlDocumentTiny::CreateFromString(const tString& asData)
	{
		TiXmlDocument *pXmlDoc = hplNew( TiXmlDocument, () );
		
		pXmlDoc->Parse(asData.c_str());
		if(pXmlDoc->Error())
		{
			tString sErrorDesc = tString(pXmlDoc->ErrorDesc());
			int lErrorRow = pXmlDoc->ErrorRow();
			int lErrorCol = pXmlDoc->ErrorCol();

			SaveErrorInfo(sErrorDesc, lErrorRow, lErrorCol);

			hplDelete( pXmlDoc );
			return false;
		}

		DestroyChildren();
		LoadFromTinyXMLData(pXmlDoc->FirstChildElement(), this);

		hplDelete( pXmlDoc );
		return true;
	}
	
	//-----------------------------------------------------------------------

	//////////////////////////////////////////////////////////////////////////
	// PRIVATE METHODS
	//////////////////////////////////////////////////////////////////////////

	//-----------------------------------------------------------------------

	bool cXmlDocumentTiny::LoadDataFromFile(const tWString& asPath)
	{
#if defined(HPL2_PS3)
		DestroyChildren();
		GetAttributeMap()->clear();
		if(Ps3ReadXml(asPath, this)) return true;
		DestroyChildren();
		GetAttributeMap()->clear();
#endif
		TiXmlDocument *pXmlDoc = hplNew( TiXmlDocument, () );
		char vInputError[256];
		vInputError[0] = '\0';
		if(CreateTinyXMLFromFile(pXmlDoc, asPath, vInputError,
			sizeof(vInputError))==false)
		{
			tString sErrorDesc = vInputError[0] != '\0' ?
				tString(vInputError) : tString(pXmlDoc->ErrorDesc());
			int lErrorRow = pXmlDoc->Error() ? pXmlDoc->ErrorRow() : 0;
			int lErrorCol = pXmlDoc->Error() ? pXmlDoc->ErrorCol() : 0;

			SaveErrorInfo(sErrorDesc, lErrorRow, lErrorCol);
	
			hplDelete( pXmlDoc );
			return false;
		}
		
		DestroyChildren();
		LoadFromTinyXMLData(pXmlDoc->FirstChildElement(), this);

        hplDelete( pXmlDoc );
		return true;
	}

	//-----------------------------------------------------------------------
	
	bool cXmlDocumentTiny::SaveDataToFile(const tWString& asPath)
	{
		TiXmlDocument *pXmlDoc = hplNew( TiXmlDocument, () );


		pXmlDoc->InsertEndChild(TiXmlElement(""));
		SaveToTinyXMLData(pXmlDoc->FirstChildElement(), this);

		bool bRet = SaveTinyXMLToFile(pXmlDoc,asPath);
		hplDelete( pXmlDoc );

		return bRet;
	}	

	//-----------------------------------------------------------------------

	void cXmlDocumentTiny::LoadFromTinyXMLData(TiXmlElement* apTinyElem, cXmlElement *apDestElem)
	{
		/////////////////////////////
		//Load the attributes
		apDestElem->SetValue(apTinyElem->Value());

        TiXmlAttribute *pAttrib = apTinyElem->FirstAttribute();
		for(; pAttrib != NULL; pAttrib = pAttrib->Next())
		{
			apDestElem->SetAttribute(pAttrib->Name(), pAttrib->Value());
		}

		/////////////////////////////
		//Load the elements
		TiXmlElement *pChildElem = apTinyElem->FirstChildElement();
		for(; pChildElem != NULL; pChildElem = pChildElem->NextSiblingElement())
		{
			cXmlElement *pDestChild = apDestElem->CreateChildElement();
			
            LoadFromTinyXMLData(pChildElem, pDestChild);
		}
	}

	//-----------------------------------------------------------------------

	void cXmlDocumentTiny::SaveToTinyXMLData(TiXmlElement* apTinyElem, cXmlElement *apSrcElem)
	{
		/////////////////////////////
		//Save the attributes
		apTinyElem->SetValue(apSrcElem->GetValue().c_str());

		tAttributeMap *pAttributeMap = apSrcElem->GetAttributeMap();
		tAttributeMapIt attrIt = pAttributeMap->begin();
		for(; attrIt != pAttributeMap->end(); ++attrIt)
		{
			apTinyElem->SetAttribute(attrIt->first.c_str(), attrIt->second.c_str());
		}

		/////////////////////////////
		//Save the elements
		cXmlNodeListIterator it = apSrcElem->GetChildIterator();
		while(it.HasNext())
		{
			cXmlElement *pChild = it.Next()->ToElement();
			
			TiXmlElement tempElem(pChild->GetValue().c_str());
			TiXmlElement* pTinyChild = static_cast<TiXmlElement*>(apTinyElem->InsertEndChild(tempElem));
			
			SaveToTinyXMLData(pTinyChild, pChild);
		}

	}

	//-----------------------------------------------------------------------

	bool cXmlDocumentTiny::CreateTinyXMLFromFile(TiXmlDocument* pDoc,
		const tWString& asPath, char *apError, size_t alErrorCapacity)
	{
		if(apError != NULL && alErrorCapacity > 0) apError[0] = '\0';
		if(pDoc == NULL)
		{
			if(apError != NULL && alErrorCapacity > 0)
				snprintf(apError, alErrorCapacity, "invalid TinyXML document");
			return false;
		}
#if defined(HPL2_VITA)
		return LoadTinyXmlDocumentFile(*pDoc, asPath,
			apError, alErrorCapacity);
#else
#if defined(HPL2_PS3)
		size_t lSize = 0;
		if(const char *pData = PS3SmallFileData(cString::To8Char(asPath), lSize))
		{
			// Line ends as TiXmlDocument::LoadFile makes them.
			std::string sText;
			sText.reserve(lSize);
			for(size_t i = 0; i < lSize; ++i)
			{
				if(pData[i] != '\r') sText += pData[i];
				else if(i + 1 == lSize || pData[i + 1] != '\n') sText += '\n';
			}
			pDoc->Clear();
			pDoc->Parse(sText.c_str(), 0, TIXML_DEFAULT_ENCODING);
			if(!pDoc->Error()) return true;
			if(apError != NULL && alErrorCapacity > 0)
				snprintf(apError, alErrorCapacity, "%s", pDoc->ErrorDesc());
			return false;
		}
#endif
		FILE *pFile = cPlatform::OpenFile(asPath, _W("rb"));
		if(pFile==NULL)
		{
			if(apError != NULL && alErrorCapacity > 0)
				snprintf(apError, alErrorCapacity, "could not open XML file");
			return false;
		}
		
		bool bRet = pDoc->LoadFile(pFile);

		if(pFile) fclose(pFile);
		if(!bRet && apError != NULL && alErrorCapacity > 0)
		{
			snprintf(apError, alErrorCapacity, "%s", pDoc->ErrorDesc());
			apError[alErrorCapacity - 1] = '\0';
		}

		return bRet;
#endif
	}

	//-----------------------------------------------------------------------

	bool cXmlDocumentTiny::SaveTinyXMLToFile(TiXmlDocument* pDoc,const tWString& asPath)
	{
		if(asPath == _W("")) return false;
		
		FILE *pFile = cPlatform::OpenFile(asPath, _W("w+"));
		if (!pFile) return false;

		bool bRet = pDoc->SaveFile(pFile);

		if(pFile) fclose(pFile);

		return bRet;
	}

	//-----------------------------------------------------------------------
}
