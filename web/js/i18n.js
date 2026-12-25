/* I18n: current language and RU/EN switching. Controllers hook into applyLang(). */
    let lang = (navigator.language || "").toLowerCase().startsWith("ru") ? "ru" : "en";
    const btnRu = document.getElementById("btn-ru");
    const btnEn = document.getElementById("btn-en");

    function applyLang() {
      document.documentElement.lang = lang;
      btnRu.classList.toggle("active", lang === "ru");
      btnEn.classList.toggle("active", lang === "en");
      document.querySelectorAll("[data-lang]").forEach(el => {
        el.classList.toggle("hidden", el.getAttribute("data-lang") !== lang);
      });
    }

    btnRu.addEventListener("click", () => { lang = "ru"; applyLang(); });
    btnEn.addEventListener("click", () => { lang = "en"; applyLang(); });
    applyLang();

