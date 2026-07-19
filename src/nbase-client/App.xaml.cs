using System;
using System.Windows;

namespace nbase_client
{
    public partial class App : Application
    {
        public static string PipeName { get; private set; } = "nbase-demo-pipe";

        protected override void OnStartup(StartupEventArgs e)
        {
            base.OnStartup(e);

            // Parse command line arguments
            string[] args = Environment.GetCommandLineArgs();
            foreach (string arg in args)
            {
                if (arg.StartsWith("--pipe-name="))
                {
                    PipeName = arg.Substring("--pipe-name=".Length);
                }
            }
        }
    }
}
