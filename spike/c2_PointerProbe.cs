// Copied into the throwaway probe project's Assets/Editor by c2_editor.py. Builds a known scene for the pointer
// spike: three cubes in a row, and the Scene view looking straight at them, orthographic, so each cube's place on
// screen is known.
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

public static class PointerProbe
{
    public static string Setup()
    {
        var scene = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
        foreach (var (name, x) in new[] { ("Probe A", -4f), ("Probe B", 0f), ("Probe C", 4f) })
        {
            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            cube.name = name;
            cube.transform.position = new Vector3(x, 0, 0);
            cube.transform.localScale = new Vector3(2.5f, 2.5f, 2.5f);
        }
        EditorSceneManager.SaveScene(scene, "Assets/Probe.unity");
        var view = SceneView.lastActiveSceneView ?? SceneView.sceneViews.Cast<SceneView>().FirstOrDefault();
        if (view == null) return "no Scene view";
        view.Focus();   // the Scene view's tab in front of the Game view's
        view.orthographic = true;
        view.in2DMode = false;
        view.LookAt(Vector3.zero, Quaternion.identity, 6f, true, true);
        view.Repaint();
        Selection.activeObject = null;
        return "ok";
    }

    /// The parent of a scene object, by name: "" when it has none.
    public static string ParentOf(string name)
    {
        var go = GameObject.Find(name);
        return go == null ? "(missing)" : go.transform.parent == null ? "" : go.transform.parent.name;
    }

    /// Where a scene object's centre is on screen, in pixels, as the Scene view shows it.
    public static string ScreenPointOf(string name)
    {
        var view = SceneView.lastActiveSceneView;
        var go = GameObject.Find(name);
        if (view == null || go == null) return "";
        // The camera draws into the bottom of the window, below the Scene view's toolbar; its pixel rect is in
        // device pixels, from the bottom left.
        float ppp = EditorGUIUtility.pixelsPerPoint;
        var cam = view.camera;
        var vp = cam.WorldToViewportPoint(go.transform.position);
        var pr = cam.pixelRect;
        float windowHeight = view.position.height * ppp;
        float x = view.position.x * ppp + pr.x + vp.x * pr.width;
        float y = view.position.y * ppp + windowHeight - (pr.y + vp.y * pr.height);
        return $"{x:0},{y:0}";
    }
}
