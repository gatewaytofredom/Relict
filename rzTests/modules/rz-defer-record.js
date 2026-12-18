(function() {
  var s = document.currentScript;
  window.RZLOG = window.RZLOG || [];
  window.RZLOG.push({
    name: s.getAttribute("data-n"),
    body: !!document.body,
    late: !!document.getElementById("late"),
    state: document.readyState
  });
  if (s.hasAttribute("data-write")) {
    document.write("<p>overwritten</p>");
  }
})();
