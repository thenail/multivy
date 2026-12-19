#include "Test.h"
#include "Unity/Hub.h"

using namespace Multivy::Core::Unity;

TEST(Unity_HubsProjectsLatestFirst)
{
    // As Hub writes it (shortened).
    auto projects = ParseProjects(LR"({"schema_version":"v1","data":{
        "C:\\Dev\\Ashen Souls":{"title":"Ashen Souls","lastModified":1773845207364,"path":"C:\\Dev\\Ashen Souls",
                                "version":"6000.3.10f1","architecture":"x86_64"},
        "C:\\Dev\\Dirtbound Stadium Series\\Game":{"title":"Game","lastModified":1792269185766,
                                "path":"C:\\Dev\\Dirtbound Stadium Series\\Game","version":"6000.3.10f1"},
        "C:\\Dev\\Old":{"lastModified":1000}}})");
    CHECK_EQ(size_t(3), projects.size());
    CHECK_EQ(std::wstring(L"Game"), projects[0].Title);
    CHECK_EQ(std::wstring(LR"(C:\Dev\Dirtbound Stadium Series\Game)"), projects[0].Path);
    CHECK_EQ(std::wstring(L"Ashen Souls"), projects[1].Title);
    CHECK_EQ(std::wstring(L"6000.3.10f1"), projects[1].Version);
    // No path or title of its own: the key, and its folder's name.
    CHECK_EQ(std::wstring(LR"(C:\Dev\Old)"), projects[2].Path);
    CHECK_EQ(std::wstring(L"Old"), projects[2].Title);

    CHECK(ParseProjects(L"").empty());
    CHECK(ParseProjects(L"{\"data\":[]}").empty());
}

TEST(Unity_EditorVersionOfAProject)
{
    CHECK_EQ(std::wstring(L"6000.3.10f1"),
             EditorVersionOf(L"m_EditorVersion: 6000.3.10f1\r\nm_EditorVersionWithRevision: 6000.3.10f1 (e35f0c77bd8e)\r\n"));
    // Only the line that is the version, wherever it is.
    CHECK_EQ(std::wstring(L"2022.3.5f1"),
             EditorVersionOf(L"m_EditorVersionWithRevision: 2022.3.5f1 (x)\nm_EditorVersion: 2022.3.5f1"));
    CHECK(EditorVersionOf(L"nothing here").empty());
}

TEST(Unity_WhereTheEditorIs)
{
    CHECK_EQ(std::wstring(LR"(C:\Program Files\Unity\Hub\Editor)"),
             InstallRoot(L"\"\"", LR"(C:\Program Files\Unity\Hub\Editor)"));
    CHECK_EQ(std::wstring(LR"(D:\Unity)"), InstallRoot(LR"("D:\\Unity\\")", LR"(C:\Default)"));
    CHECK_EQ(std::wstring(LR"(C:\Default)"), InstallRoot(L"", LR"(C:\Default)"));

    auto located = ParseEditors(LR"({"schema_version":"v2","data":[
        {"version":"2022.3.5f1","location":["E:\\Unity 2022\\Editor\\Unity.exe"],"manual":true},
        {"version":"broken"}]})");
    CHECK_EQ(size_t(1), located.size());

    auto candidates = EditorCandidates(L"2022.3.5f1", LR"(C:\Hub)", located);
    CHECK_EQ(size_t(2), candidates.size());
    CHECK_EQ(std::wstring(LR"(E:\Unity 2022\Editor\Unity.exe)"), candidates[0]);
    CHECK_EQ(std::wstring(LR"(C:\Hub\2022.3.5f1\Editor\Unity.exe)"), candidates[1]);
    CHECK(EditorCandidates(L"", LR"(C:\Hub)", located).empty());
}
