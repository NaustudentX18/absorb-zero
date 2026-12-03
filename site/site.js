// Absorb Zero — landing page behaviour.
//
// The page works without this file: the navigation is plain anchors and the
// FAQ is plain details elements. All this adds is the small-screen menu and
// the year in the footer.

(function () {
  "use strict";

  // The small-screen menu.
  var burger = document.getElementById("burger");
  var nav = document.getElementById("nav");
  if (burger && nav) {
    burger.addEventListener("click", function () {
      var open = nav.classList.toggle("open");
      burger.setAttribute("aria-expanded", open ? "true" : "false");
    });
    nav.addEventListener("click", function (event) {
      if (event.target.tagName === "A") {
        nav.classList.remove("open");
        burger.setAttribute("aria-expanded", "false");
      }
    });
  }

  // The year in the footer.
  var year = document.getElementById("year");
  if (year) {
    year.textContent = String(new Date().getFullYear());
  }
})();
